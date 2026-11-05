#define _GNU_SOURCE
#include "policy.h"
#include "control.h"
#include "json.h"
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <errno.h>
#include "compat.h"
unsigned bs_auth_remaining(long long start, long long now) {
    if (start <= 0 || now < start || now - start >= 600)
        return 0;
    return (unsigned)(600 - (now - start));
}
static uint64_t content_hash(const unsigned char *p, size_t size) {
    uint64_t h = 14695981039346656037ull;
    while (size--) {
        h ^= *p++;
        h *= 1099511628211ull;
    }
    return h;
}
int bs_export_write(int dir, const char *url, bs_export_identity *identity) {
    if (!identity || !bs_auth_url_valid(url)) {
        errno = EINVAL;
        return -1;
    }
    int fd =
        openat(dir, BS_EXPORT_NAME, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    char text[1024];
    int n = snprintf(text, sizeof text,
                     "braillescale sign-in link (temporary; expires in ten minutes)\n%s\n", url);
    struct stat st;
    size_t done = 0;
    while (done < (size_t)n) {
        ssize_t wrote = write(fd, text + done, (size_t)n - done);
        if (wrote < 0 && errno == EINTR)
            continue;
        if (wrote <= 0)
            break;
        done += (size_t)wrote;
    }
    int ok = done == (size_t)n && !fsync(fd) && !fstat(fd, &st);
    close(fd);
    if (!ok) {
        unlinkat(dir, BS_EXPORT_NAME, 0);
        return -1;
    }
    identity->dev = (uint64_t)st.st_dev;
    identity->ino = (uint64_t)st.st_ino;
    identity->content_hash = content_hash((const unsigned char *)text, (size_t)n);
    return 0;
}
int bs_export_remove(int dir, const bs_export_identity *identity) {
    struct stat st;
    /* Open with O_NOFOLLOW, then stat the held object. Never follow a replaced link. */
    int fd = openat(dir, BS_EXPORT_NAME, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return errno == ENOENT ? 0 : -1;
    unsigned char text[1025];
    ssize_t size = read(fd, text, sizeof text);
    int ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && size > 0 && size < 1025 &&
             content_hash(text, (size_t)size) == identity->content_hash;
    close(fd);
    if (!ok) {
        errno = ESTALE;
        return -1;
    }
    return unlinkat(dir, BS_EXPORT_NAME, 0) ? -1 : 1;
}
int bs_debug_record(const unsigned char *e, size_t n) {
    if (!e || n < 72 || e[0] != 0xfe || e[1] != 0xca || e[2] != 0xad || e[3] != 0xbe)
        return 0;
    uint32_t c = ~0u;
    for (int i = 0; i < 60; i++) {
        c ^= e[i];
        for (int b = 0; b < 8; b++)
            c = (c >> 1) ^ ((c & 1) ? 0xedb88320u : 0);
    }
    uint32_t expected =
        (uint32_t)e[60] | (uint32_t)e[61] << 8 | (uint32_t)e[62] << 16 | (uint32_t)e[63] << 24;
    return c == expected && !memcmp(e + 24, "DevDebug\0", 9);
}
int bs_debug_read(const char *path) {
    unsigned char e[128];
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, e, sizeof e);
    close(fd);
    return n == 128 && bs_debug_record(e, (size_t)n);
}
int bs_password_valid(const char *s) {
    if (!s)
        return 0;
    size_t n = strnlen(s, 130);
    if (n > 128)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (s[i] < 33 || s[i] > 126 || s[i] == ':')
            return 0;
    return 1;
}
unsigned bs_mount_id(const char *path, const char *mountinfo) {
    if (strcmp(path, "/mnt/usb") && strcmp(path, "/mnt/sd"))
        return 0;
    struct stat s;
    if (lstat(path, &s) || !S_ISDIR(s.st_mode))
        return 0;
    FILE *f = fopen(mountinfo, "r");
    if (!f)
        return 0;
    char line[4096];
    unsigned found_id = 0;
    while (fgets(line, sizeof line, f)) {
        char root[512], point[512], options[512];
        int id, parent;
        unsigned major, minor;
        if (sscanf(line, "%d %d %u:%u %511s %511s %511s", &id, &parent, &major, &minor, root, point,
                   options) == 7 &&
            !strcmp(point, path) && major != 0 && id > 0) {
            /* Ambiguous stacked mounts are not an approved share root. */
            if (found_id) {
                fclose(f);
                return 0;
            }
            found_id = (unsigned)id;
        }
    }
    fclose(f);
    return found_id;
}
int bs_mount_allowed(const char *path, const char *mountinfo) {
    return bs_mount_id(path, mountinfo) != 0;
}
int bs_share_root(const char *path) {
    if (!strcmp(path, "/mnt/user/userdata") || !strcmp(path, "/mnt/user/userdata/documents")) {
        char real[512];
        struct stat st;
        return realpath(path, real) && !strcmp(real, path) && !lstat(path, &st) &&
               S_ISDIR(st.st_mode);
    }
    return bs_mount_allowed(path, "/proc/self/mountinfo");
}
int bs_serve_config(int share, int debug, char *out, size_t cap) {
    const char *s;
    if (share && debug)
        s = "{\"TCP\":{\"22\":{\"TCPForward\":\"127.0.0.1:22\"},\"445\":{\"TCPForward\":\"127.0.0."
            "1:1445\"},\"873\":{\"TCPForward\":\"127.0.0.1:1873\"}}}";
    else if (share)
        s = "{\"TCP\":{\"445\":{\"TCPForward\":\"127.0.0.1:1445\"},\"873\":{\"TCPForward\":\"127.0."
            "0.1:1873\"}}}";
    else if (debug)
        s = "{\"TCP\":{\"22\":{\"TCPForward\":\"127.0.0.1:22\"}}}";
    else
        s = "{}";
    if (strlen(s) >= cap)
        return -1;
    strcpy(out, s);
    return 0;
}
int bs_serve_owned(const char *text) {
    bs_json j;
    if (bs_json_parse(&j, text, strlen(text)))
        return 0;
    if (bs_json_equal(&j, 0, "null"))
        return 1;
    if (j.t[0].type != BS_J_OBJECT)
        return 0;
    if (!j.t[0].count)
        return 1;
    if (j.t[0].count != 1)
        return 0;
    int tcp = bs_json_get(&j, 0, "TCP");
    if (tcp < 0 || j.t[tcp].type != BS_J_OBJECT)
        return 0;
    for (int k = tcp + 1; k < j.t[tcp].next;) {
        char port[16], dest[64];
        if (bs_json_string(&j, k, port, sizeof port) < 0)
            return 0;
        const char *expected = !strcmp(port, "22")    ? "127.0.0.1:22"
                               : !strcmp(port, "445") ? "127.0.0.1:1445"
                               : !strcmp(port, "873") ? "127.0.0.1:1873"
                                                      : NULL;
        int val = k + 1;
        if (!expected || j.t[val].type != BS_J_OBJECT || j.t[val].count != 1 ||
            bs_json_string(&j, bs_json_get(&j, val, "TCPForward"), dest, sizeof dest) < 0 ||
            strcmp(dest, expected))
            return 0;
        k = j.t[val].next;
    }
    return 1;
}
int bs_write_rsync_mode(FILE *f, int ro, int usb, int sd, int passwordless) {
    if (fprintf(f,
                "address = 127.0.0.1\nport = 1873\nmax connections = 2\nuse chroot = yes\nuid = "
                "0\ngid = 0\nstrict modes = yes\nread only = %s\nlist = yes\nmunge "
                "symlinks = yes\nrefuse options = links copy-links copy-dirlinks keep-dirlinks "
                "devices specials owner group perms super\nfilter = - .*\nlog file = "
                "/dev/null\npid file = /run/braillescale/rsync.pid\n",
                ro ? "yes" : "no") < 0)
        return -1;
    if (!passwordless &&
        fprintf(
            f,
            "auth users = braillescale\nsecrets file = /mnt/profile/braillescale/rsync.secret\n") <
            0)
        return -1;
    const char *names[] = {"internal", "documents", "usb", "sd"},
               *roots[] = {"/mnt/user/userdata", "/mnt/user/userdata/documents", "/mnt/usb",
                           "/mnt/sd"};
    for (int i = 0; i < 4; i++)
        if ((i < 2 || (i == 2 && usb) || (i == 3 && sd)) && bs_share_root(roots[i]))
            if (fprintf(f, "\n[%s]\npath = %s\n", names[i], roots[i]) < 0)
                return -1;
    return ferror(f) ? -1 : 0;
}
int bs_write_rsync(FILE *f, int ro, int usb, int sd) {
    return bs_write_rsync_mode(f, ro, usb, sd, 0);
}

#define _GNU_SOURCE
#include "policy.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
static void exports(void) {
    char tmp[] = "/tmp/braillescale-export-XXXXXX";
    assert(mkdtemp(tmp));
    int dir = open(tmp, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(dir >= 0);
    bs_export_identity id;
    assert(bs_auth_remaining(100, 100) == 600);
    assert(bs_auth_remaining(100, 699) == 1);
    assert(bs_auth_remaining(100, 700) == 0);
    assert(bs_auth_remaining(100, 99) == 0);
    assert(!bs_export_write(dir, "https://login.tailscale.com/a/ab123", &id));
    struct stat st;
    assert(!fstatat(dir, BS_EXPORT_NAME, &st, AT_SYMLINK_NOFOLLOW));
    assert((st.st_mode & 0777) == 0600);
    assert(bs_export_write(dir, "https://login.tailscale.com/a/ab123", &id) < 0);
    assert(bs_export_remove(dir, &id) == 1);
    assert(faccessat(dir, BS_EXPORT_NAME, F_OK, 0) < 0);
    assert(!symlinkat("/no/such/private-state", dir, BS_EXPORT_NAME));
    assert(bs_export_write(dir, "https://login.tailscale.com/a/ab123", &id) < 0);
    assert(!unlinkat(dir, BS_EXPORT_NAME, 0));
    assert(!bs_export_write(dir, "https://login.tailscale.com/a/ab123", &id));
    assert(!renameat(dir, BS_EXPORT_NAME, dir, "original"));
    int fd = openat(dir, BS_EXPORT_NAME, O_CREAT | O_WRONLY | O_EXCL, 0600);
    assert(fd >= 0);
    close(fd);
    assert(bs_export_remove(dir, &id) < 0);
    assert(!faccessat(dir, BS_EXPORT_NAME, F_OK, 0));
    unlinkat(dir, BS_EXPORT_NAME, 0);
    assert(!renameat(dir, "original", dir, BS_EXPORT_NAME));
    id.dev ^= 1;
    id.ino ^= 1; /* reinserted media may get a different device/inode */
    assert(bs_export_remove(dir, &id) == 1);
    close(dir);
    rmdir(tmp);
}
static unsigned crc(const unsigned char *p, size_t n) {
    unsigned c = ~0u;
    while (n--) {
        c ^= *p++;
        for (int b = 0; b < 8; b++)
            c = (c >> 1) ^ ((c & 1) ? 0xedb88320u : 0);
    }
    return c;
}
int main(void) {
    if (getenv("BS_TEST_INTERNAL_ROOTS")) {
        assert(bs_share_root("/mnt/user/userdata"));
        assert(bs_share_root("/mnt/user/userdata/documents"));
        assert(!bs_share_root("/mnt/user"));
        assert(!bs_share_root("/mnt/profile"));
        assert(!bs_share_root("/mnt/user/privatedata"));
        assert(!bs_share_root("/mnt/user/userdata/../privatedata"));
        assert(!bs_share_root("/mnt/user/userdata/.private"));
        puts("policy: exact user-visible roots allowed; parent/private roots denied");
        return 0;
    }
    exports();
    unsigned char e[128] = {0xfe, 0xca, 0xad, 0xbe};
    memcpy(e + 24, "DevDebug", 9);
    unsigned c = crc(e, 60);
    memcpy(e + 60, &c, 4);
    assert(bs_debug_record(e, sizeof e));
    e[0] = 0;
    c = crc(e, 60);
    memcpy(e + 60, &c, 4);
    assert(!bs_debug_record(e, sizeof e));
    e[0] = 0xfe;
    c = crc(e, 60);
    memcpy(e + 60, &c, 4);
    assert(!bs_debug_record(e, 63));
    e[1] ^= 1;
    assert(!bs_debug_record(e, sizeof e));
    e[1] ^= 1;
    memcpy(e + 24, "DevDebugX", 10);
    c = crc(e, 60);
    memcpy(e + 60, &c, 4);
    assert(!bs_debug_record(e, sizeof e));
    assert(!bs_debug_read("/no/such/eeprom"));
    char out[1024];
    assert(!bs_serve_config(1, 1, out, sizeof out));
    assert(strstr(out, "127.0.0.1:22"));
    assert(strstr(out, "127.0.0.1:1445"));
    assert(strstr(out, "127.0.0.1:1873"));
    assert(!strstr(out, "127.0.0.1:873"));
    assert(!strstr(out, "AllowFunnel"));
    assert(!bs_serve_config(0, 0, out, sizeof out));
    assert(!strcmp(out, "{}"));
    assert(bs_serve_owned("null"));
    assert(bs_serve_owned("{}"));
    assert(bs_serve_owned("{\"TCP\":{\"445\":{\"TCPForward\":\"127.0.0.1:1445\"}}}"));
    assert(!bs_serve_owned("{\"TCP\":{\"873\":{\"TCPForward\":\"127.0.0.1:873\"}}}"));
    assert(!bs_serve_owned("{\"AllowFunnel\":{\"x\":true}}"));
    assert(!bs_serve_owned("{\"TCP\":{\"445\":{\"TCPForward\":\"0.0.0.0:1445\"}}}"));
    assert(
        !bs_serve_owned("{\"TCP\":{\"445\":{\"TCPForward\":\"127.0.0.1:1445\",\"HTTPS\":true}}}"));
    assert(!bs_mount_allowed("/mnt/usb", "/no/mount/table"));
    assert(!bs_mount_allowed("/mnt/profile", "/proc/self/mountinfo"));
    assert(bs_password_valid("long-enough-password"));
    assert(bs_password_valid("short"));
    assert(bs_password_valid("x"));
    assert(bs_password_valid(""));
    assert(!bs_password_valid(NULL));
    assert(!bs_password_valid("long-enough\npassword"));
    assert(!bs_password_valid("long:enoughpassword"));
    char *config = NULL;
    size_t length = 0;
    FILE *f = open_memstream(&config, &length);
    assert(f);
    assert(!bs_write_rsync(f, 1, 0, 0));
    assert(!fclose(f));
    assert(strstr(config, "address = 127.0.0.1\nport = 1873"));
    assert(strstr(config, "read only = yes"));
    assert(strstr(config, "use chroot = yes"));
    assert(strstr(config, "munge symlinks = yes"));
    assert(strstr(config, "filter = - .*"));
    assert(strstr(config, "auth users = braillescale"));
    assert(!strstr(config, "path = /\n"));
    free(config);
    puts("policy: EEPROM CRC/debug, tailnet forwarding, mount guard, password bounds passed");
    return 0;
}

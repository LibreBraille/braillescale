/* Small root-owned supervisor. Never edits boot, EEPROM, SSH or vendor services. */
#define _GNU_SOURCE
#include "control.h"
#include "policy.h"
#include "json.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include "compat.h"
#define ROOT "/mnt/user/.owner-apps/braillescale"
#define STATE "/mnt/profile/braillescale"
#define RUN "/run/braillescale"
#define API RUN "/tailscaled.sock"
#define SAMBA ROOT "/samba/launch.sh"
#define EEPROM "/sys/bus/i2c/devices/0-0050/eeprom"
#define AUTH_TTL 600
typedef struct {
    char path[128];
    uint64_t dev, ino, content_hash;
} export_record;
typedef struct {
    bs_snapshot s;
    pid_t tailscaled, smbd, rsync;
    int connected, want_sharing, usb, sd, applied_share, applied_debug, applied_valid;
    int initialized, login_requested, cleanup_failed, journal_dirty;
    unsigned long long usb_dev, sd_dev;
    unsigned usb_mount_id, sd_mount_id;
    time_t auth_started, last_tick, startup_deadline, next_network_try, next_share_try;
    unsigned retry_seconds;
    char session_url[BS_URL_MAX];
    export_record exports[3];
    int exported_current[3];
} supervisor;
static volatile sig_atomic_t quitting;
static void signal_quit(int n) {
    (void)n;
    quitting = 1;
}
static void message(supervisor *v, int err, const char *s) {
    v->s.error = err;
    snprintf(v->s.message, sizeof v->s.message, "%s", s);
}
static int private_dir(const char *path) {
    struct stat s;
    if (lstat(path, &s)) {
        if (errno != ENOENT || mkdir(path, 0700))
            return -1;
        if (lstat(path, &s))
            return -1;
    }
    if (!S_ISDIR(s.st_mode) || s.st_uid != 0 || (s.st_mode & 0077)) {
        errno = EPERM;
        return -1;
    }
    return 0;
}
static int atomic_file(const char *path, const void *data, size_t len) {
    char temp[256];
    if (snprintf(temp, sizeof temp, "%s.new", path) >= (int)sizeof temp)
        return -1;
    int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    int ok = 0;
    size_t done = 0;
    while (done < len) {
        ssize_t n = write(fd, (const char *)data + done, len - done);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            goto out;
        done += (size_t)n;
    }
    if (fsync(fd))
        goto out;
    if (rename(temp, path))
        goto out;
    char parent[256];
    snprintf(parent, sizeof parent, "%s", path);
    char *slash = strrchr(parent, '/');
    if (!slash)
        goto out;
    *slash = 0;
    int directory = open(parent, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (directory < 0)
        goto out;
    int durable = fsync(directory);
    close(directory);
    if (durable)
        goto out;
    ok = 1;
out:
    close(fd);
    if (!ok)
        unlink(temp);
    return ok ? 0 : -1;
}
static int save_settings(supervisor *v) {
    unsigned char data[8] = {'B',
                             'S',
                             2,
                             (unsigned char)!!v->s.read_only,
                             (unsigned char)!!v->s.network_desired,
                             (unsigned char)!!v->s.sharing_desired,
                             0,
                             0};
    return atomic_file(STATE "/settings", data, sizeof data);
}
static void load_settings(supervisor *v) {
    unsigned char b[8];
    struct stat settings_stat;
    int fd = open(STATE "/settings", O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd >= 0) {
        if (!fstat(fd, &settings_stat) && S_ISREG(settings_stat.st_mode) &&
            settings_stat.st_uid == 0 && !(settings_stat.st_mode & 0077) &&
            (settings_stat.st_size == 4 || settings_stat.st_size == 8)) {
            ssize_t n = read(fd, b, sizeof b);
            if (n == 4 && b[0] == 'B' && b[1] == 'S' && b[2] == 1 && b[3] <= 1)
                v->s.read_only = b[3];
            else if (n == 8 && b[0] == 'B' && b[1] == 'S' && b[2] == 2 && b[3] <= 1 && b[4] <= 1 &&
                     b[5] <= 1 && !b[6] && !b[7]) {
                v->s.read_only = b[3];
                v->s.network_desired = b[4];
                v->s.sharing_desired = b[5];
            }
        }
        close(fd);
    }
    struct stat st;
    int secret_valid = !lstat(STATE "/rsync.secret", &st) && S_ISREG(st.st_mode) &&
                       st.st_uid == 0 && !(st.st_mode & 0077);
    v->s.password_set = secret_valid;
    v->s.passwordless = 0; /* legacy protected installation */
    fd = open(STATE "/access.mode", O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd >= 0) {
        unsigned char mode[4];
        v->s.password_set = 0;
        if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == 0 && !(st.st_mode & 0077) &&
            st.st_size == 4 && read(fd, mode, sizeof mode) == 4 && mode[0] == 'B' &&
            mode[1] == 'A' && mode[2] == 1) {
            v->s.password_set = mode[3] == 1 && secret_valid;
            v->s.passwordless = mode[3] == 2;
        }
        close(fd);
    } else if (errno != ENOENT)
        v->s.password_set = 0;
}
static int access_mode(supervisor *v, unsigned char mode) {
    unsigned char data[4] = {'B', 'A', 1, mode};
    int result = atomic_file(STATE "/access.mode", data, sizeof data);
    v->s.password_set = !result && mode == 1;
    v->s.passwordless = !result && mode == 2;
    if (result)
        v->want_sharing = 0;
    return result;
}
static int save_exports(supervisor *v) {
    int result = atomic_file(STATE "/exports", v->exports, sizeof v->exports);
    v->journal_dirty = !!result;
    return result;
}
static void cleanup_exports(supervisor *v) {
    const char *roots[] = {"/mnt/user/userdata/documents", "/mnt/usb", "/mnt/sd"};
    int changed = 0, pending = 0;
    for (int i = 0; i < 3; i++) {
        export_record *r = &v->exports[i];
        if (!r->path[0])
            continue;
        if (!bs_share_root(roots[i])) {
            pending = 1;
            continue;
        }
        int dir = open(roots[i], O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (dir < 0) {
            pending = 1;
            continue;
        }
        bs_export_identity identity = {r->dev, r->ino, r->content_hash};
        struct stat st;
        int same_device = !fstat(dir, &st) && (uint64_t)st.st_dev == r->dev;
        int result = bs_export_remove(dir, &identity);
        close(dir);
        if (result == 1 || (result == 0 && same_device)) {
            memset(r, 0, sizeof *r);
            v->exported_current[i] = 0;
            changed = 1;
        } else
            pending = 1;
    }
    v->s.export_path[0] = 0;
    if (changed && save_exports(v))
        message(v, EIO, "Sign-in cleanup journal could not be saved");
    if (pending)
        message(v, EAGAIN, "Sign-in cleanup pending; reinsert storage or remove changed file");
}
static void recover_exports(supervisor *v) {
    int fd = open(STATE "/exports", O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return;
    export_record r[3];
    if (read(fd, r, sizeof r) == sizeof r) {
        const char *paths[] = {"/mnt/user/userdata/documents/braillescale-sign-in.txt",
                               "/mnt/usb/braillescale-sign-in.txt",
                               "/mnt/sd/braillescale-sign-in.txt"};
        for (int i = 0; i < 3; i++)
            if (memchr(r[i].path, 0, sizeof r[i].path) && !strcmp(r[i].path, paths[i]))
                v->exports[i] = r[i];
    }
    close(fd);
    cleanup_exports(v);
}
static int export_url(supervisor *v, int which) {
    const char *roots[] = {"/mnt/user/userdata/documents", "/mnt/usb", "/mnt/sd"};
    if (which < 0 || which > 2 || !v->s.auth_url[0] || !v->auth_started ||
        !bs_auth_remaining(v->auth_started, bs_monotonic_ms() / 1000)) {
        errno = ETIMEDOUT;
        return -1;
    }
    if (!bs_share_root(roots[which])) {
        errno = ENODEV;
        return -1;
    }
    if (v->exports[which].path[0]) {
        if (!v->exported_current[which]) {
            errno = EBUSY;
            return -1;
        }
        snprintf(v->s.export_path, sizeof v->s.export_path, "%s", v->exports[which].path);
        return 0;
    }
    int dir = open(roots[which], O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dir < 0)
        return -1;
    bs_export_identity identity;
    int result = bs_export_write(dir, v->s.auth_url, &identity);
    close(dir);
    if (result)
        return -1;
    export_record *r = &v->exports[which];
    snprintf(r->path, sizeof r->path, "%s/" BS_EXPORT_NAME, roots[which]);
    r->dev = identity.dev;
    r->ino = identity.ino;
    r->content_hash = identity.content_hash;
    v->exported_current[which] = 1;
    if (save_exports(v)) {
        int saved_error = errno, removed = -1;
        int cleanup_dir = open(roots[which], O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (cleanup_dir >= 0) {
            removed = bs_export_remove(cleanup_dir, &identity);
            close(cleanup_dir);
        }
        if (removed >= 0)
            memset(r, 0, sizeof *r);
        /* If media disappeared during rollback, keep the pending record and
         * retry durable journaling/cleanup on later supervisor ticks. */
        v->exported_current[which] = 0;
        if (removed < 0)
            message(v, EAGAIN, "Export journal failed; sign-in cleanup is pending");
        errno = saved_error ? saved_error : EIO;
        return -1;
    }
    strcpy(v->s.export_path, r->path);
    return 0;
}
static int child_running(pid_t *pid) {
    if (*pid <= 0)
        return 0;
    pid_t result = waitpid(*pid, NULL, WNOHANG);
    if (result == 0)
        return 1;
    if (result == *pid || (result < 0 && errno == ECHILD))
        *pid = 0;
    return 0;
}
static pid_t spawn(char *const argv[], int input) {
    pid_t expected_parent = getpid();
    pid_t p = fork();
    if (p != 0)
        return p;
    int death_signal = !strcmp(argv[0], ROOT "/bin/tailscaled") ? SIGKILL : SIGTERM;
    if (prctl(PR_SET_PDEATHSIG, death_signal) || getppid() != expected_parent)
        _exit(127);
    setsid();
    int score = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
    if (score >= 0) {
        write(score, "600", 3);
        close(score);
    }
    int d = open("/dev/null", O_RDWR);
    if (input >= 0)
        dup2(input, 0);
    else if (d >= 0)
        dup2(d, 0);
    if (d >= 0) {
        dup2(d, 1);
        dup2(d, 2);
    }
    for (int fd = 3; fd < 256; fd++)
        close(fd);
    execv(argv[0], argv);
    _exit(127);
}
static void stop_child_for(pid_t *pid, int grace_ms) {
    if (*pid <= 0)
        return;
    kill(-*pid, SIGTERM);
    kill(*pid, SIGTERM);
    for (int n = 0; n < grace_ms / 50; n++) {
        int st;
        pid_t p = waitpid(*pid, &st, WNOHANG);
        if (p == *pid || (p < 0 && errno == ECHILD)) {
            *pid = 0;
            return;
        }
        bs_sleep_ms(50);
    }
    kill(-*pid, SIGKILL);
    kill(*pid, SIGKILL);
    waitpid(*pid, 0, 0);
    *pid = 0;
}
static void stop_child(pid_t *pid) { stop_child_for(pid, 1000); }
static int command(char *const argv[], int input) {
    pid_t p = spawn(argv, input);
    if (p < 0)
        return -1;
    int attempts =
        argv[1] && (!strcmp(argv[1], "stopcleanup") || !strcmp(argv[1], "password")) ? 400 : 100;
    for (int n = 0; n < attempts; n++) {
        int st;
        pid_t r = waitpid(p, &st, WNOHANG);
        if (r == p)
            return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
        if (r < 0)
            return -1;
        bs_sleep_ms(50);
    }
    stop_child(&p);
    errno = ETIMEDOUT;
    return -1;
}
static int api(const char *method, const char *path, const char *body, const char *tag,
               char *response, size_t cap, char *newtag, size_t tagcap) {
    return bs_localapi(API, method, path, body, tag, response, cap, newtag, tagcap);
}
static int serve(supervisor *v, int share, int debug) {
    char current[65536], tag[256], desired[1024], reply[4096];
    if (api("GET", "/localapi/v0/serve-config", NULL, NULL, current, sizeof current, tag,
            sizeof tag) != 200)
        return -1;
    if (!bs_serve_owned(current)) {
        errno = EPERM;
        message(v, EPERM, "Unrelated Tailscale service configuration; access denied");
        return -1;
    }
    if (!tag[0]) {
        errno = EPROTO;
        return -1;
    }
    /* Prior process/mount cleanup may have taken seconds. Never rearm from a
     * debug value sampled before it or before the preceding LocalAPI GET. */
    v->s.debug_allowed = bs_debug_read(EEPROM);
    debug = debug && v->s.debug_allowed;
    if (bs_serve_config(share, debug, desired, sizeof desired))
        return -1;
    if (api("POST", "/localapi/v0/serve-config", desired, tag, reply, sizeof reply, NULL, 0) != 200)
        return -1;
    v->applied_share = share;
    v->applied_debug = debug;
    v->applied_valid = 1;
    v->s.ssh_forwarded = debug;
    return 0;
}
static int stop_sharing(supervisor *v) {
    /* Revoke tailnet file ports before waiting for process/mount cleanup. */
    if (v->tailscaled > 0 && v->s.state == BS_CONNECTED && (v->applied_share || v->applied_debug)) {
        if (serve(v, 0, 0)) {
            stop_child(&v->tailscaled);
            v->s.state = BS_STOPPED;
            v->s.ssh_forwarded = 0;
            v->initialized = 0;
            v->applied_valid = 0;
        }
    }
    stop_child_for(&v->smbd, 20000);
    stop_child(&v->rsync);
    char *args[] = {SAMBA, "stopcleanup", NULL};
    int result = command(args, -1);
    v->s.sharing = 0;
    v->cleanup_failed = !!result;
    if (result) {
        v->want_sharing = 0;
        message(v, EIO, "Private service cleanup failed; sharing locked");
    }
    return result;
}
static int write_configs(supervisor *v) {
    if (private_dir(STATE "/samba") || private_dir(RUN "/samba"))
        return -1;
    char cfg[8192];
    int n = snprintf(
        cfg, sizeof cfg,
        "[global]\nserver role = standalone server\nsecurity = user\nntlm auth = "
        "ntlmv2-only\nworkgroup = WORKGROUP\nnetbios name = BRAILLESCALE\ninterfaces = "
        "127.0.0.1\nbind interfaces only = yes\nsmb ports = 1445\ndisable netbios = yes\nserver "
        "min protocol = SMB2_02\nserver max protocol = SMB3\nmap to guest = %s\nrestrict "
        "anonymous = %d\nguest account = braillescale\nnull passwords = no\nload printers = "
        "no\nprinting = bsd\nprintcap name = /dev/null\ndisable "
        "spoolss = yes\nmax smbd processes = 3\nmax connections = 2\nsmb2 max read = 65536\nsmb2 "
        "max write = 65536\nsmb2 max trans = 65536\nsmb2 max credits = 64\naio read size = 0\naio "
        "write size = 0\naio max threads = 2\nncalrpc dir = /run/braillescale/samba\nallow "
        "insecure wide links = no\nlog level = 0\nlogging = file\nlog file = /dev/null\nlock "
        "directory = /run/braillescale/samba\nstate directory = "
        "/mnt/profile/braillescale/samba\ncache directory = /run/braillescale/samba\npid directory "
        "= /run/braillescale/samba\nprivate dir = /mnt/profile/braillescale/samba\npassdb backend "
        "= tdbsam:/mnt/profile/braillescale/samba/passdb.tdb\nserver multi channel support = "
        "no\nwide links = no\nfollow symlinks = no\nusershare allow guests = no\n\n",
        v->s.passwordless ? "Bad User" : "Never", v->s.passwordless ? 0 : 2);
    const char *names[] = {"internal", "usb", "sd"},
               *paths[] = {"/share/internal", "/share/usb", "/share/sd"};
    for (int i = 0; i < 3; i++)
        if ((i == 0 && bs_share_root("/mnt/user/userdata")) || (i == 1 && v->usb) ||
            (i == 2 && v->sd)) {
            int add =
                snprintf(cfg + n, sizeof cfg - (size_t)n,
                         "[%s]\npath = %s\nread only = %s\n%sforce "
                         "user = root\nforce group = root\nguest ok = %s\nguest only = %s\nfollow "
                         "symlinks = "
                         "no\nwide links = no\nveto files = /.*/\ndelete veto files = "
                         "no\ncreate mask = 0600\ndirectory mask = 0700\n\n",
                         names[i], paths[i], v->s.read_only ? "yes" : "no",
                         v->s.passwordless ? "valid users =\n" : "valid users = braillescale\n",
                         v->s.passwordless ? "yes" : "no", v->s.passwordless ? "yes" : "no");
            if (add < 0 || (size_t)add >= sizeof cfg - (size_t)n)
                return -1;
            n += add;
        }
    if (atomic_file(STATE "/samba/smb.conf", cfg, (size_t)n))
        return -1;
    char *text = NULL;
    size_t size = 0;
    FILE *f = open_memstream(&text, &size);
    if (!f)
        return -1;
    int ok = bs_write_rsync_mode(f, v->s.read_only, v->usb, v->sd, v->s.passwordless);
    if (fclose(f))
        ok = -1;
    if (!ok)
        ok = atomic_file(STATE "/rsyncd.conf", text, size);
    free(text);
    return ok;
}
static unsigned long mem_available(void) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f)
        return 0;
    char line[256];
    unsigned long kb = 0;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "MemAvailable: %lu kB", &kb) == 1)
            break;
    fclose(f);
    return kb;
}
static int start_sharing(supervisor *v) {
    if (v->cleanup_failed) {
        errno = EBUSY;
        return -1;
    }
    if (!v->s.password_set && !v->s.passwordless) {
        errno = EACCES;
        return -1;
    }
    if (mem_available() < 48 * 1024) {
        errno = ENOMEM;
        return -1;
    }
    if (write_configs(v))
        return -1;
    char *smb[] = {SAMBA, "start", NULL};
    char *rs[] = {"/usr/bin/rsync", "--daemon", "--no-detach", "--config=" STATE "/rsyncd.conf",
                  NULL};
    v->smbd = spawn(smb, -1);
    v->rsync = spawn(rs, -1);
    if (v->smbd < 0 || v->rsync < 0) {
        stop_sharing(v);
        return -1;
    } /* Allow bounded startup; later ticks also detect exit. */
    bs_sleep_ms(100);
    if (!child_running(&v->smbd) || !child_running(&v->rsync)) {
        stop_sharing(v);
        return -1;
    }
    v->s.sharing = 1;
    return 0;
}
static int password(supervisor *v, const char *secret) {
    if (!bs_password_valid(secret)) {
        errno = EINVAL;
        return -1;
    }
    if (stop_sharing(v))
        return -1;
    /* A failed attempt to protect a guest share must never restore guest access. */
    if (access_mode(v, 0))
        return -1;
    if (!secret[0]) {
        v->s.passwordless = 1;
        if (private_dir(STATE "/samba") || private_dir(RUN "/samba") || write_configs(v) ||
            (unlink(STATE "/rsync.secret") && errno != ENOENT) || access_mode(v, 2)) {
            v->s.passwordless = 0;
            v->want_sharing = 0;
            return -1;
        }
        v->next_share_try = 0;
        message(v, 0, "Passwordless tailnet access selected");
        return 0;
    }
    if (private_dir(STATE "/samba") || private_dir(RUN "/samba") || write_configs(v))
        return -1;
    int fds[2];
    if (pipe2(fds, O_CLOEXEC))
        return -1;
    char buf[BS_PASSWORD_MAX * 2 + 4];
    int n = snprintf(buf, sizeof buf, "%s\n%s\n", secret, secret);
    if (write(fds[1], buf, (size_t)n) != n) {
        close(fds[0]);
        close(fds[1]);
        memset(buf, 0, sizeof buf);
        return -1;
    }
    close(fds[1]);
    char *args[] = {SAMBA, "password", NULL};
    int ok = command(args, fds[0]);
    close(fds[0]);
    if (!ok) {
        n = snprintf(buf, sizeof buf, "braillescale:%s\n", secret);
        ok = atomic_file(STATE "/rsync.secret", buf, (size_t)n);
    }
    memset(buf, 0, sizeof buf);
    if (!ok)
        ok = access_mode(v, 1);
    if (ok) {
        int saved_error = errno ? errno : EIO;
        v->want_sharing = 0;
        /* A timed-out wrapper must finish verified mount/process cleanup. */
        stop_sharing(v);
        errno = saved_error;
        return -1;
    }
    v->next_share_try = 0;
    message(v, 0, "Share password saved");
    return 0;
}
static int start_network(supervisor *v) {
    if (v->tailscaled > 0)
        return 0;
    if (stop_sharing(v)) {
        errno = EBUSY;
        return -1;
    }
    if (mem_available() < 64 * 1024) {
        errno = ENOMEM;
        return -1;
    }
    /* Network agent installs marker only with tested deny-by-default netstack. */
    int marker = open(ROOT "/network/tailnet-default-deny", O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (marker < 0) {
        errno = EPERM;
        return -1;
    }
    char check[64] = {0};
    ssize_t count = read(marker, check, sizeof check - 1);
    close(marker);
    if (count < 1 || strcmp(check, "braillescale-netstack-default-deny-v2\n")) {
        errno = EPERM;
        return -1;
    }
    setenv("GOMEMLIMIT", "48MiB", 1);
    setenv("GOGC", "50", 1);
    setenv("GOMAXPROCS", "1", 1);
    setenv("TS_NO_LOGS_NO_SUPPORT", "true", 1);
    char *args[] = {ROOT "/bin/tailscaled", "--tun=userspace-networking",
                    "--socket=" API,        "--state=" STATE "/tailscaled.state",
                    "--statedir=" STATE,    "--port=0",
                    "--no-logs-no-support", NULL};
    v->initialized = 0;
    v->login_requested = 0;
    v->applied_valid = 0;
    v->applied_share = 0;
    v->applied_debug = 0;
    v->s.ssh_forwarded = 0;
    v->s.address[0] = 0;
    v->tailscaled = spawn(args, -1);
    if (v->tailscaled < 0)
        return -1;
    v->connected = 1;
    v->want_sharing = v->s.sharing_desired && (v->s.password_set || v->s.passwordless);
    v->startup_deadline = (time_t)(bs_monotonic_ms() / 1000) + 20;
    v->s.state = BS_STARTING;
    return 0;
}
static void cancel_login(supervisor *v) {
    cleanup_exports(v);
    memset(v->session_url, 0, sizeof v->session_url);
    memset(v->s.auth_url, 0, sizeof v->s.auth_url);
    v->auth_started = 0;
    v->s.auth_seconds_left = 0;
    memset(v->exported_current, 0, sizeof v->exported_current);
}
static void disconnect(supervisor *v) {
    /* Stop ingress before potentially slow backend teardown. Identity persists. */
    stop_child(&v->tailscaled);
    stop_sharing(v);
    v->connected = 0;
    v->initialized = 0;
    v->login_requested = 0;
    v->want_sharing = 0;
    v->applied_valid = 0;
    v->s.ssh_forwarded = 0;
    v->s.state = BS_STOPPED;
    v->s.address[0] = 0;
    cancel_login(v);
}
static void schedule_reconnect(supervisor *v) {
    unsigned delay = v->retry_seconds ? v->retry_seconds : 5;
    v->next_network_try = (time_t)(bs_monotonic_ms() / 1000) + delay;
    v->retry_seconds = delay < 30 ? delay * 2 : 60;
}
static void fail_closed(supervisor *v, int error, const char *reason) {
    /* Close ingress before any LocalAPI retries or slow backend cleanup. */
    stop_child(&v->tailscaled);
    disconnect(v);
    schedule_reconnect(v);
    message(v, error, reason);
}
static void refresh(supervisor *v) {
    time_t now = (time_t)(bs_monotonic_ms() / 1000);
    v->last_tick = now;
    if (v->auth_started && !bs_auth_remaining(v->auth_started, now)) {
        disconnect(v);
        schedule_reconnect(v);
        message(v, ETIMEDOUT, "Sign-in expired; connect again");
        return;
    }
    if (v->journal_dirty)
        save_exports(v);
    if (!v->auth_started)
        cleanup_exports(v);
    if (v->tailscaled <= 0) {
        if (!v->s.network_desired || now < v->next_network_try)
            return;
        if (start_network(v)) {
            int reason = errno ? errno : EIO;
            schedule_reconnect(v);
            message(v, reason, "Network startup unavailable; will retry");
            return;
        }
    }
    int status;
    if (waitpid(v->tailscaled, &status, WNOHANG) == v->tailscaled) {
        v->tailscaled = 0;
        disconnect(v);
        schedule_reconnect(v);
        v->s.state = BS_ERROR;
        message(v, EIO, "Network service stopped; will retry");
        return;
    }
    char response[65536];
    int code = api("GET", "/localapi/v0/status?peers=false", NULL, NULL, response, sizeof response,
                   NULL, 0);
    if (code != 200) {
        if (v->initialized) {
            fail_closed(v, EIO, "Network control failed; disconnected for safety");
        } else if (now >= v->startup_deadline) {
            fail_closed(v, ETIMEDOUT, "Network startup timed out");
        }
        return;
    }
    bs_json parsed;
    char version[160];
    if (bs_json_parse(&parsed, response, strlen(response)) ||
        bs_json_string(&parsed, bs_json_get(&parsed, 0, "Version"), version, sizeof version) < 0 ||
        !strstr(version, "braillescale-serveonly2")) {
        fail_closed(v, EPERM, "Network binary lacks required access policy");
        return;
    }
    bs_snapshot decoded = v->s;
    if (bs_status_decode(response, strlen(response), &decoded)) {
        fail_closed(v, EPROTO, "Invalid network status; disconnected for safety");
        return;
    }
    if (!v->initialized) {
        char out[4096];
        if (api("PATCH", "/localapi/v0/prefs",
                "{\"WantRunning\":true,\"WantRunningSet\":true,\"RunSSH\":false,\"RunSSHSet\":true,"
                "\"CorpDNS\":false,\"CorpDNSSet\":true}",
                NULL, out, sizeof out, NULL, 0) != 200) {
            fail_closed(v, EIO, "Network preferences unavailable; will retry");
            return;
        }
        v->initialized = 1;
        v->retry_seconds = 5;
        v->next_network_try = 0;
    }
    if (decoded.state == BS_NEEDS_LOGIN && !v->login_requested) {
        char out[4096];
        if (api("POST", "/localapi/v0/login-interactive", NULL, NULL, out, sizeof out, NULL, 0) ==
            204)
            v->login_requested = 1;
    }
    v->s.state = decoded.state;
    strcpy(v->s.address, decoded.address);
    if (decoded.state == BS_NEEDS_LOGIN && decoded.auth_url[0]) {
        if (strcmp(decoded.auth_url, v->session_url)) {
            cancel_login(v);
            strcpy(v->session_url, decoded.auth_url);
            v->auth_started = now;
        }
        if (!bs_auth_remaining(v->auth_started, now)) {
            disconnect(v);
            message(v, ETIMEDOUT, "Sign-in expired; connect again");
            return;
        }
        strcpy(v->s.auth_url, decoded.auth_url);
        v->s.auth_seconds_left = bs_auth_remaining(v->auth_started, now);
    } else if (v->session_url[0])
        cancel_login(v);
    if (v->s.state == BS_CONNECTED) {
        int debug = bs_debug_read(EEPROM);
        v->s.debug_allowed = debug;
        unsigned usb_id = bs_mount_id("/mnt/usb", "/proc/self/mountinfo"),
                 sd_id = bs_mount_id("/mnt/sd", "/proc/self/mountinfo");
        int usb = usb_id != 0, sd = sd_id != 0;
        struct stat ust = {0}, sst = {0};
        if (usb)
            stat("/mnt/usb", &ust);
        if (sd)
            stat("/mnt/sd", &sst);
        int changed = v->usb != usb || v->sd != sd || v->usb_mount_id != usb_id ||
                      v->sd_mount_id != sd_id || v->usb_dev != (unsigned long long)ust.st_dev ||
                      v->sd_dev != (unsigned long long)sst.st_dev;
        v->usb = usb;
        v->sd = sd;
        v->usb_dev = (unsigned long long)ust.st_dev;
        v->sd_dev = (unsigned long long)sst.st_dev;
        v->usb_mount_id = usb_id;
        v->sd_mount_id = sd_id;
        if (v->s.sharing && (changed || mem_available() < 32 * 1024)) {
            stop_sharing(v);
            if (mem_available() < 32 * 1024) {
                v->want_sharing = 0;
                v->next_share_try = now + 30;
                message(v, ENOMEM, "Sharing stopped to preserve device memory");
            }
        }
        v->want_sharing = v->s.sharing_desired && (v->s.password_set || v->s.passwordless) &&
                          !v->cleanup_failed && now >= v->next_share_try;
        if (v->want_sharing && !v->s.sharing) {
            if (start_sharing(v)) {
                v->want_sharing = 0;
                v->next_share_try = now + 30;
                message(v, errno ? errno : EIO, "File services could not start; will retry");
            }
        }
        if (v->s.sharing) {
            if (!child_running(&v->smbd) || !child_running(&v->rsync)) {
                stop_sharing(v);
                v->want_sharing = 0;
                v->next_share_try = now + 30;
                message(v, EIO, "File services stopped; will retry");
            }
        }
        if (!v->applied_valid || v->applied_debug != debug || v->applied_share != v->s.sharing) {
            if (serve(v, v->s.sharing, debug)) { /* Failure to revoke must close all ingress. */
                fail_closed(v, EPERM, "Service policy failed; disconnected for safety");
            }
        }
    } else {
        if (v->s.sharing)
            stop_sharing(v);
        v->applied_valid = 0;
        v->s.ssh_forwarded = 0;
    }
    v->last_tick = now;
}
static void action(supervisor *v, bs_request *r) {
    v->s.error = 0;
    v->s.message[0] = 0;
    switch (r->action) {
    case BS_REFRESH:
        refresh(v);
        break;
    case BS_CONNECT: {
        int previous = v->s.network_desired;
        v->s.network_desired = 1;
        if (save_settings(v)) {
            v->s.network_desired = previous;
            message(v, EIO, "Connection preference could not be saved");
            break;
        }
        v->next_network_try = 0;
        v->next_share_try = 0;
        v->retry_seconds = 5;
        refresh(v);
        break;
    }
    case BS_DISCONNECT:
    case BS_CANCEL_LOGIN: {
        v->s.network_desired = 0;
        int failed = save_settings(v);
        if (failed) { /* Missing settings default OFF after an interrupted write. */
            unlink(STATE "/settings");
            v->s.sharing_desired = 0;
            v->s.read_only = 1;
        }
        disconnect(v);
        v->next_network_try = 0;
        message(v, failed ? EIO : 0,
                failed ? "Disconnected; settings could not be saved"
                       : "Disconnected; sharing preference retained");
        break;
    }
    case BS_SHARING: {
        int previous = v->s.sharing_desired;
        v->s.sharing_desired = !!r->value;
        if (save_settings(v)) {
            if (r->value)
                v->s.sharing_desired = previous;
            else {
                unlink(STATE "/settings");
                v->s.network_desired = 0;
                v->s.read_only = 1;
                disconnect(v);
            }
            message(v, EIO, "Sharing preference could not be saved");
            break;
        }
        v->next_share_try = 0;
        if (!r->value || v->cleanup_failed)
            stop_sharing(v);
        refresh(v);
        if (r->value && !v->s.sharing && !v->s.error)
            message(v, 0, "Sharing selected; starts when connected and access is configured");
        break;
    }
    case BS_READ_ONLY:
        v->s.read_only = !!r->value;
        if (save_settings(v)) {
            unlink(STATE "/settings");
            v->s.network_desired = 0;
            v->s.sharing_desired = 0;
            v->s.read_only = 1;
            disconnect(v);
            message(v, EIO, "Write preference could not be saved; disconnected for safety");
            break;
        }
        if (v->s.sharing)
            stop_sharing(v);
        v->next_share_try = 0;
        refresh(v);
        break;
    case BS_PASSWORD:
        if (password(v, r->secret))
            message(v, errno ? errno : EIO, "Password setup failed");
        refresh(v);
        break;
    case BS_EXPORT_INTERNAL:
    case BS_EXPORT_USB:
    case BS_EXPORT_SD:
        if (export_url(v, r->action - BS_EXPORT_INTERNAL)) {
            if (!v->s.message[0])
                message(v, errno, "Sign-in export unavailable or file already exists");
        } else
            message(v, 0, "Sign-in file saved; removed after sign-in or expiry");
        break;
    case BS_SHUTDOWN:
        disconnect(v);
        quitting = 1;
        break;
    default:
        message(v, EINVAL, "Unknown request");
        break;
    }
    if (v->cleanup_failed)
        message(v, EIO, "Private service cleanup failed; sharing locked");
    memset(r->secret, 0, sizeof r->secret);
    v->s.busy = 0;
}
static int self_test(void) {
    struct stat st;
    if (bs_monotonic_ms() <= 0 || stat("/", &st) || !S_ISDIR(st.st_mode) ||
        fstat(STDOUT_FILENO, &st))
        return 1;
    int test_socket = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (test_socket < 0)
        return 1;
    int socket_type = 0;
    socklen_t length = sizeof socket_type;
    int socket_ok = !getsockopt(test_socket, SOL_SOCKET, SO_TYPE, &socket_type, &length) &&
                    socket_type == SOCK_STREAM;
    close(test_socket);
    if (!socket_ok)
        return 1;
    supervisor v = {0};
    v.s.read_only = 1;
    if (start_sharing(&v) != -1 || errno != EACCES || v.tailscaled)
        return 1;
    bs_request r = {0};
    r.action = BS_PASSWORD;
    strcpy(r.secret, "bad\n"); /* validation must precede all filesystem/process actions */
    if (bs_password_valid(r.secret))
        return 1;
    unsigned char e[128] = {0};
    if (bs_debug_record(e, sizeof e))
        return 1;
    puts("controller self-test passed");
    return 0;
}
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--self-test"))
        return self_test();
    if (argc == 2 && !strcmp(argv[1], "--shutdown")) {
        struct stat socket_stat;
        if (lstat(BS_CONTROL_SOCKET, &socket_stat))
            return errno == ENOENT ? 0 : 1;
        bs_control *client = bs_control_open(NULL);
        if (!client)
            return 1;
        int result = bs_control_submit(client, BS_SHUTDOWN, 0, NULL);
        if (!result) {
            do {
                result = bs_control_poll(client);
                if (!result)
                    bs_sleep_ms(10);
            } while (!result);
        }
        int ok = result == 1 && !bs_control_snapshot(client)->error;
        bs_control_close(client);
        return ok ? 0 : 1;
    }
    if (argc == 3 && !strcmp(argv[1], "--probe")) {
        char text[65536];
        bs_snapshot s = {0};
        if (bs_localapi(argv[2], "GET", "/localapi/v0/status?peers=false", NULL, NULL, text,
                        sizeof text, NULL, 0) != 200 ||
            bs_status_decode(text, strlen(text), &s))
            return 1;
        puts(s.state == BS_CONNECTED ? "connected" : "other");
        return 0;
    }
    if (geteuid() != 0)
        return 1;
    umask(0077);
    if (private_dir(RUN) || private_dir(STATE))
        return 1;
    int lock = open(RUN "/controller.lock", O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB))
        return 1;
    if (argc == 2 && !strcmp(argv[1], "--daemon")) {
        pid_t p = fork();
        if (p < 0)
            return 1;
        if (p > 0)
            return 0;
        setsid();
        int null = open("/dev/null", O_RDWR);
        if (null >= 0) {
            dup2(null, 0);
            dup2(null, 1);
            dup2(null, 2);
            if (null > 2)
                close(null);
        }
    }
    signal(SIGTERM, signal_quit);
    signal(SIGINT, signal_quit);
    signal(SIGPIPE, SIG_IGN);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return 1;
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    strcpy(a.sun_path, BS_CONTROL_SOCKET);
    unlink(a.sun_path);
    if (bind(fd, (void *)&a, sizeof a) || chmod(a.sun_path, 0600) || listen(fd, 4))
        return 1;
    supervisor v = {0};
    v.s.state = BS_STOPPED;
    v.s.read_only = 1;
    load_settings(&v);
    recover_exports(&v);
    while (!quitting) {
        struct pollfd p = {fd, POLLIN, 0};
        int ready = poll(&p, 1, 1000);
        if (ready > 0 && (p.revents & POLLIN)) {
            int c = accept4(fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
            if (c >= 0) {
                struct ucred cred;
                socklen_t len = sizeof cred;
                if (!getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cred, &len) && cred.uid == 0) {
                    bs_request r = {0};
                    size_t used = 0;
                    time_t end = (time_t)(bs_monotonic_ms() / 1000) + 2;
                    while (used < sizeof r && (time_t)(bs_monotonic_ms() / 1000) < end) {
                        struct pollfd cp = {c, POLLIN, 0};
                        if (poll(&cp, 1, 100) <= 0)
                            continue;
                        ssize_t n = read(c, (char *)&r + used, sizeof r - used);
                        if (n <= 0)
                            break;
                        used += (size_t)n;
                    }
                    if (used == sizeof r && r.magic == BS_WIRE_MAGIC &&
                        memchr(r.secret, 0, sizeof r.secret)) {
                        action(&v, &r);
                        bs_response reply = {.magic = BS_WIRE_MAGIC, .snapshot = v.s};
                        size_t sent = 0;
                        while (sent < sizeof reply) {
                            ssize_t n =
                                send(c, (char *)&reply + sent, sizeof reply - sent, MSG_NOSIGNAL);
                            if (n <= 0)
                                break;
                            sent += (size_t)n;
                        }
                    }
                    memset(&r, 0, sizeof r);
                }
                close(c);
            }
        }
        if (!quitting && (time_t)(bs_monotonic_ms() / 1000) - v.last_tick >= 2)
            refresh(&v);
    }
    disconnect(&v);
    unlink(BS_CONTROL_SOCKET);
    close(fd);
    close(lock);
    return 0;
}

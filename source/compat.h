#ifndef BS_COMPAT_H
#define BS_COMPAT_H
/* Modern cross-compiler headers default to time64 and C23 libc entry points,
 * but the target has glibc 2.26. Where the ABI is unchanged, bind to the old
 * symbol names. Where it changed (stat, clock_gettime), call the kernel with
 * an explicit struct layout. Include this after the ordinary system headers. */
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <poll.h>
#include <sys/socket.h>
#ifdef __arm__
#include <sys/syscall.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
extern int bs_old_getsockopt(int, int, int, void *, socklen_t *) __asm__("getsockopt");
extern int bs_old_sscanf(const char *, const char *, ...) __asm__("__isoc99_sscanf");
extern unsigned long long bs_old_strtoull(const char *, char **, int) __asm__("strtoull");
extern unsigned long bs_old_strtoul(const char *, char **, int) __asm__("strtoul");
extern int bs_old_prctl(int, ...) __asm__("prctl");
#define getsockopt bs_old_getsockopt
#define sscanf bs_old_sscanf
#define strtoull bs_old_strtoull
#define strtoul bs_old_strtoul
#define prctl bs_old_prctl
struct bs_kernel_stat64 {
    uint64_t dev;
    unsigned char pad0[4];
    uint32_t old_ino, mode, nlink, uid, gid;
    uint64_t rdev;
    unsigned char pad3[4];
    int64_t size;
    uint32_t blksize;
    uint64_t blocks;
    uint32_t atime_sec, atime_ns, mtime_sec, mtime_ns, ctime_sec, ctime_ns;
    uint64_t ino;
};
_Static_assert(sizeof(struct bs_kernel_stat64) == 104, "ARM kernel stat64 layout");
static inline void bs_stat_copy(struct stat *s, const struct bs_kernel_stat64 *k) {
    memset(s, 0, sizeof *s);
    s->st_dev = k->dev;
    s->st_ino = k->ino;
    s->st_mode = k->mode;
    s->st_nlink = k->nlink;
    s->st_uid = k->uid;
    s->st_gid = k->gid;
    s->st_size = k->size;
}
static inline int bs_stat_path(const char *p, struct stat *s, int flags) {
    struct bs_kernel_stat64 k;
    int rc = (int)syscall(SYS_fstatat64, AT_FDCWD, p, &k, flags);
    if (!rc)
        bs_stat_copy(s, &k);
    return rc;
}
static inline int bs_stat_fd(int fd, struct stat *s) {
    struct bs_kernel_stat64 k;
    int rc = (int)syscall(SYS_fstat64, fd, &k);
    if (!rc)
        bs_stat_copy(s, &k);
    return rc;
}
#define stat(p, s) bs_stat_path((p), (s), 0)
#define lstat(p, s) bs_stat_path((p), (s), AT_SYMLINK_NOFOLLOW)
#define fstat(fd, s) bs_stat_fd((fd), (s))
#endif
static inline long long bs_monotonic_ms(void) {
#ifdef __arm__
    /* Linux 5.10 has the time64 syscall, which takes two signed 64-bit words. */
    struct {
        int64_t seconds, nanoseconds;
    } t = {0, 0};
    if (syscall(SYS_clock_gettime64, CLOCK_MONOTONIC, &t))
        return 0;
    return t.seconds * 1000 + t.nanoseconds / 1000000;
#else
    struct timespec t = {0, 0};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
#endif
}
static inline void bs_sleep_ms(int ms) { poll(NULL, 0, ms); }
#endif

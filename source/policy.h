#ifndef BS_POLICY_H
#define BS_POLICY_H
#include <stddef.h>
#include <stdio.h>
#include <stdint.h>
#define BS_EXPORT_NAME "braillescale-sign-in.txt"
typedef struct {
    uint64_t dev, ino, content_hash;
} bs_export_identity;
unsigned bs_auth_remaining(long long started, long long now);
/* directory_fd must be an export root (bs_export_root). The file is created
 * with O_EXCL, so an existing user file is never overwritten. */
int bs_export_write(int directory_fd, const char *url, bs_export_identity *identity);
/* Returns 1 if removed, 0 if absent, and -1 if the file changed or cannot be
 * read. The match uses a content hash, so cleanup still works when reinserted
 * media gets a new device or inode number. */
int bs_export_remove(int directory_fd, const bs_export_identity *identity);
/* Accepts only the internal documents folder, and /mnt/usb and /mnt/sd while
 * something is mounted there. */
int bs_export_root(const char *path);
int bs_debug_record(const unsigned char *bytes, size_t length);
int bs_debug_read(const char *path);
int bs_mount_allowed(const char *path, const char *mountinfo);
unsigned bs_mount_id(const char *path, const char *mountinfo);
/* The Tailscale serve configuration: SSH on port 22 when DEBUG, otherwise nothing. */
int bs_serve_config(int debug, char *out, size_t capacity);
/* Whether a serve configuration holds only forwards braillescale sets up. */
int bs_serve_owned(const char *json);
#endif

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
/* Caller opens an approved mounted allowroot. Never overwrites a user file. */
int bs_export_write(int directory_fd, const char *url, bs_export_identity *identity);
/* 1 removed, 0 absent, -1 replaced/unavailable. Fingerprint permits cleanup
 * after media is reinserted with a different device/inode number. */
int bs_export_remove(int directory_fd, const bs_export_identity *identity);
int bs_debug_record(const unsigned char *bytes, size_t length);
int bs_debug_read(const char *path);
int bs_mount_allowed(const char *path, const char *mountinfo);
unsigned bs_mount_id(const char *path, const char *mountinfo);
int bs_password_valid(const char *password);
int bs_serve_config(int sharing, int debug, char *out, size_t capacity);
int bs_serve_owned(const char *json);
/* Fixed allowroots only, removable roots require actual mounts. */
int bs_share_root(const char *path);
int bs_write_rsync(FILE *f, int read_only, int usb, int sd);
int bs_write_rsync_mode(FILE *f, int read_only, int usb, int sd, int passwordless);
#endif

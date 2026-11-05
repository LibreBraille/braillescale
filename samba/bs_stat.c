#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "compat.h"

/* Only the metadata formats required by launcher/install guards are accepted.
 * compat.h uses Linux ARM stat64 syscalls, avoiding modern glibc stat/time ABIs.
 * Like stat(1) without -L, inspect the named symlink itself. */
int main(int argc, char **argv)
{
    struct stat info;
    if (argc != 4 || strcmp(argv[1], "-c") != 0 ||
        (strcmp(argv[2], "%u") != 0 && strcmp(argv[2], "%a") != 0 &&
         strcmp(argv[2], "%d:%i") != 0)) {
        fputs("usage: bs-stat -c FORMAT PATH\n", stderr);
        return 2;
    }
    if (lstat(argv[3], &info) != 0) {
        perror("bs-stat");
        return 1;
    }
    if (strcmp(argv[2], "%u") == 0) {
        printf("%ju\n", (uintmax_t)info.st_uid);
    } else if (strcmp(argv[2], "%a") == 0) {
        printf("%jo\n", (uintmax_t)(info.st_mode & 07777));
    } else {
        printf("%ju:%ju\n", (uintmax_t)info.st_dev, (uintmax_t)info.st_ino);
    }
    return ferror(stdout) ? 1 : 0;
}

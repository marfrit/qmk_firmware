// SPDX-License-Identifier: GPL-2.0-or-later
// QAP'LA: File-backed EEPROM emulation
// Persists keymap state atomically in ~/.config/qapla/eeprom[_vial].bin

#include "eeprom_driver.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PATH_MAX
#    define PATH_MAX 4096
#endif

#ifdef VIAL_ENABLE
#    define QAPLA_EEPROM_FILENAME "eeprom_vial.bin"
#else
#    define QAPLA_EEPROM_FILENAME "eeprom.bin"
#endif

static uint8_t buffer[EEPROM_SIZE];
static char    eeprom_path[PATH_MAX];
static bool    path_resolved = false;
static bool    path_writable = false;

static int ensure_parent_dir(const char *filepath) {
    char tmp[PATH_MAX];
    int  n = snprintf(tmp, sizeof(tmp), "%s", filepath);
    if (n < 0 || (size_t)n >= sizeof(tmp)) return -1;

    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0700) < 0 && errno != EEXIST) {
                return -1;
            }
            *p = '/';
        }
    }
    return 0;
}

static void resolve_path(void) {
    if (path_resolved) return;
    path_resolved = true;
    path_writable = false;

    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0] == '/') {
        int n = snprintf(eeprom_path, sizeof(eeprom_path), "%s/qapla/%s", xdg, QAPLA_EEPROM_FILENAME);
        if (n > 0 && (size_t)n < sizeof(eeprom_path)) {
            path_writable = true;
            return;
        }
    }

    const char *home = getenv("HOME");
    if (!home || home[0] != '/') {
        struct passwd *pw = getpwuid(getuid());
        if (pw && pw->pw_dir && pw->pw_dir[0] == '/') {
            home = pw->pw_dir;
        } else {
            home = NULL;
        }
    }

    if (home) {
        int n = snprintf(eeprom_path, sizeof(eeprom_path), "%s/.config/qapla/%s", home, QAPLA_EEPROM_FILENAME);
        if (n > 0 && (size_t)n < sizeof(eeprom_path)) {
            path_writable = true;
            return;
        }
    }

    // Refuse insecure world-writable /tmp fallback: operate in-memory only.
    fprintf(stderr, "qapla: warning: cannot determine user config dir; EEPROM is volatile (in-memory only)\n");
}

static void load_eeprom(void) {
    resolve_path();
    if (!path_writable) return;

    int fd = open(eeprom_path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return;

    size_t total = 0;
    while (total < sizeof(buffer)) {
        ssize_t r = read(fd, buffer + total, sizeof(buffer) - total);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (r == 0) break;
        total += (size_t)r;
    }
    close(fd);
}

static void save_eeprom(void) {
    resolve_path();
    if (!path_writable) return;
    if (ensure_parent_dir(eeprom_path) < 0) {
        fprintf(stderr, "qapla: warning: failed to create EEPROM directory: %s\n", strerror(errno));
        return;
    }

    char tmp_path[PATH_MAX];
    int  n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%ld", eeprom_path, (long)getpid());
    if (n < 0 || (size_t)n >= sizeof(tmp_path)) return;

    unlink(tmp_path);
    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) {
        fprintf(stderr, "qapla: warning: failed to open temp EEPROM file %s: %s\n", tmp_path, strerror(errno));
        return;
    }

    size_t total = 0;
    while (total < sizeof(buffer)) {
        ssize_t w = write(fd, buffer + total, sizeof(buffer) - total);
        if (w < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "qapla: warning: EEPROM write failed: %s\n", strerror(errno));
            close(fd);
            unlink(tmp_path);
            return;
        }
        total += (size_t)w;
    }

    if (fsync(fd) < 0) {
        fprintf(stderr, "qapla: warning: EEPROM fsync failed: %s\n", strerror(errno));
    }
    if (close(fd) < 0) {
        fprintf(stderr, "qapla: warning: EEPROM close failed: %s\n", strerror(errno));
        unlink(tmp_path);
        return;
    }

    if (rename(tmp_path, eeprom_path) < 0) {
        fprintf(stderr, "qapla: warning: EEPROM rename failed: %s\n", strerror(errno));
        unlink(tmp_path);
    }
}

void eeprom_driver_init(void) {
    memset(buffer, 0xFF, sizeof(buffer));
    load_eeprom();
}

void eeprom_driver_erase(void) {
    memset(buffer, 0xFF, sizeof(buffer));
    save_eeprom();
}

void eeprom_driver_format(bool erase) {
    if (erase) {
        eeprom_driver_erase();
    }
}

void eeprom_read_block(void *buf, const void *addr, size_t len) {
    uintptr_t offset = (uintptr_t)addr;
    if (offset > sizeof(buffer) || len > sizeof(buffer) - offset) {
        memset(buf, 0xFF, len);
        return;
    }
    memcpy(buf, &buffer[offset], len);
}

void eeprom_write_block(const void *buf, void *addr, size_t len) {
    uintptr_t offset = (uintptr_t)addr;
    if (offset > sizeof(buffer) || len > sizeof(buffer) - offset) return;
    memcpy(&buffer[offset], buf, len);
    save_eeprom();
}

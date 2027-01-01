// SPDX-License-Identifier: GPL-2.0-or-later
// QAP'LA: File-backed EEPROM for Windows
// Persists atomically in %APPDATA%\qapla\eeprom.bin

#include "eeprom_driver.h"
#include <io.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static uint8_t buffer[EEPROM_SIZE];
static char    eeprom_path[MAX_PATH];
static bool    path_resolved = false;
static bool    path_writable = false;

static void resolve_path(void) {
    if (path_resolved) return;
    path_resolved = true;
    path_writable = false;

    const char *base = getenv("APPDATA");
    if (!base || !base[0]) base = getenv("LOCALAPPDATA");
    if (base && base[0]) {
        char dir[MAX_PATH];
        int  dn = snprintf(dir, sizeof(dir), "%s\\qapla", base);
        int  fn = snprintf(eeprom_path, sizeof(eeprom_path), "%s\\qapla\\eeprom.bin", base);
        if (dn > 0 && (size_t)dn < sizeof(dir) && fn > 0 && (size_t)fn < sizeof(eeprom_path)) {
            CreateDirectoryA(dir, NULL);
            path_writable = true;
            return;
        }
    }

    const char *profile = getenv("USERPROFILE");
    if (profile && profile[0]) {
        char dir1[MAX_PATH], dir2[MAX_PATH];
        int  d1 = snprintf(dir1, sizeof(dir1), "%s\\.config", profile);
        int  d2 = snprintf(dir2, sizeof(dir2), "%s\\.config\\qapla", profile);
        int  fn = snprintf(eeprom_path, sizeof(eeprom_path), "%s\\.config\\qapla\\eeprom.bin", profile);
        if (d1 > 0 && (size_t)d1 < sizeof(dir1) && d2 > 0 && (size_t)d2 < sizeof(dir2) && fn > 0 && (size_t)fn < sizeof(eeprom_path)) {
            CreateDirectoryA(dir1, NULL);
            CreateDirectoryA(dir2, NULL);
            path_writable = true;
            return;
        }
    }

    fprintf(stderr, "qapla: warning: APPDATA/USERPROFILE unset; EEPROM is volatile (in-memory only)\n");
}

static void load_eeprom(void) {
    resolve_path();
    if (!path_writable) return;
    FILE *f = fopen(eeprom_path, "rb");
    if (f) {
        (void)fread(buffer, 1, sizeof(buffer), f);
        fclose(f);
    }
}

static void save_eeprom(void) {
    resolve_path();
    if (!path_writable) return;

    char tmp_path[MAX_PATH];
    int  n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%lu", eeprom_path, (unsigned long)GetCurrentProcessId());
    if (n < 0 || (size_t)n >= sizeof(tmp_path)) return;

    FILE *f = fopen(tmp_path, "wb");
    if (!f) {
        fprintf(stderr, "qapla: warning: failed to open temp EEPROM file %s\n", tmp_path);
        return;
    }

    size_t written = fwrite(buffer, 1, sizeof(buffer), f);
    int    flushed = fflush(f);
    int    synced  = _commit(_fileno(f));
    int    closed  = fclose(f);

    if (written != sizeof(buffer) || flushed != 0 || synced != 0 || closed != 0) {
        fprintf(stderr, "qapla: warning: EEPROM write failed\n");
        DeleteFileA(tmp_path);
        return;
    }

    if (!MoveFileExA(tmp_path, eeprom_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        fprintf(stderr, "qapla: warning: EEPROM atomic replace failed (error %lu)\n", (unsigned long)GetLastError());
        DeleteFileA(tmp_path);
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

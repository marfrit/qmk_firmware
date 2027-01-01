// SPDX-License-Identifier: GPL-2.0-or-later
// QAP'LA: QMK As Process, Linux Adaptation

#include "platform_deps.h"
#include "platform.h"
#include <signal.h>
#include <stdlib.h>
#include <stdio.h>

static volatile sig_atomic_t running = 1;

static void signal_handler(int sig) {
    (void)sig;
    running = 0;
}

int qapla_running(void) {
    return running;
}

void qapla_request_exit(void) {
    running = 0;
}

void platform_setup(void) {
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
}

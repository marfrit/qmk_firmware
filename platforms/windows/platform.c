// SPDX-License-Identifier: GPL-2.0-or-later
// QAP'LA: Windows platform setup

#include "platform_deps.h"
#include "platform.h"
#include <windows.h>
#include <stdio.h>

static volatile LONG running = 1;

static BOOL WINAPI console_handler(DWORD event) {
    if (event == CTRL_C_EVENT || event == CTRL_CLOSE_EVENT || event == CTRL_BREAK_EVENT) {
        InterlockedExchange(&running, 0);
        return TRUE;
    }
    return FALSE;
}

int qapla_running(void) {
    return InterlockedCompareExchange(&running, 0, 0) != 0;
}

void qapla_request_exit(void) {
    InterlockedExchange(&running, 0);
}

void platform_setup(void) {
    SetConsoleCtrlHandler(console_handler, TRUE);
}

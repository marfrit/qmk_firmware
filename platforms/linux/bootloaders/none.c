// SPDX-License-Identifier: GPL-2.0-or-later

#include "bootloader.h"
#include "platform.h"

void bootloader_jump(void) {
    qapla_request_exit();
}

void mcu_reset(void) {
    qapla_request_exit();
}

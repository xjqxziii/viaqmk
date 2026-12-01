/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum wireless_mode {
    MODE_USB = 0x11,
    MODE_2G4 = 0x30,
    MODE_BT1 = 0x31,
    MODE_BT2 = 0x32,
    MODE_BT3 = 0x33,
};

enum radio_connection_status {
    RADIO_PAIRING = 0x31,
    RADIO_CONNECTED = 0x32,
    RADIO_DISCONNECTED = 0x33,
    RADIO_RECONNECTING = 0x35,
    RADIO_REJECTED = 0x36,
};

void indicators_init(void);
bool indicators_usb_powered(void);
void indicators_select_mode(enum wireless_mode mode, bool pairing, bool manual);
void indicators_radio_status(enum radio_connection_status status);
void indicators_set_battery(uint8_t percentage);
void indicators_set_asleep(bool asleep);
void indicators_os_mode(bool mac);
void indicators_factory_reset(void);
void indicators_task(bool caps_lock);

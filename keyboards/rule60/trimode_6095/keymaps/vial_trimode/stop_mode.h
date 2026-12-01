/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <stdint.h>

enum rule60_stop_event {
    RULE60_STOP_KEY = 1,
    RULE60_STOP_RADIO = 2,
    RULE60_STOP_USB = 4,
    RULE60_STOP_ENTERED = 128,
};

uint8_t rule60_stop_until_activity(void);

/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <stdbool.h>
#include <stdint.h>

void settings_storage_finish_startup(void);
void settings_storage_task(void);
bool settings_storage_save_pending(void);
void settings_storage_report(uint8_t *report);

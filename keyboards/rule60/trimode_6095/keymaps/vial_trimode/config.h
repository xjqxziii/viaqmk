/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "../vial/config.h"

#define NO_USB_STARTUP_CHECK
#define NKRO_DEFAULT_ON true

#undef DYNAMIC_KEYMAP_LAYER_COUNT
#define DYNAMIC_KEYMAP_LAYER_COUNT 32

/* Vial GUI exposes at most 128 entries for each dynamic feature. */
#define DYNAMIC_KEYMAP_MACRO_COUNT 128
#define VIAL_TAP_DANCE_ENTRIES 128
#define VIAL_COMBO_ENTRIES 128
#define VIAL_KEY_OVERRIDE_ENTRIES 128
#define VIAL_ALT_REPEAT_KEY_ENTRIES 128

/* Keep enough room for all tables and a macro buffer larger than 3 KiB. */
#define RULE60_LEGACY_LAYER_COUNT 4
#define RULE60_LEGACY_EEPROM_SIZE 4096
#undef TRANSIENT_EEPROM_SIZE
#define TRANSIENT_EEPROM_SIZE (12 * 1024)

#define UART_DRIVER SD1
#define UART_TX_PIN A9
#define UART_RX_PIN A10
#define UART_TX_PAL_MODE 7
#define UART_RX_PAL_MODE 7

#define WS2812_DI_PIN C15
#ifdef RGBLIGHT_ENABLE
#    define RGBLIGHT_LED_COUNT 31
#    define RGBLIGHT_DEFAULT_ON false
#    define RGBLIGHT_SLEEP
#    define RGBLIGHT_ANIMATIONS
#else
#    define WS2812_LED_COUNT 1
#endif

#ifdef RULE60_PERSISTENT_SETTINGS
#    define EEPROM_SIZE TRANSIENT_EEPROM_SIZE
#    define SPI_DRIVER SPIDQ
#    define SPI_SCK_PIN B3
#    define SPI_MISO_PIN B4
#    define SPI_MOSI_PIN B5
#    define EXTERNAL_FLASH_SPI_SLAVE_SELECT_PIN C12
#    define EXTERNAL_FLASH_SIZE (1024UL * 1024)
#endif

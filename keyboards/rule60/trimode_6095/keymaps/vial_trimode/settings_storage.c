/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "settings_storage.h"

#include "bootmagic.h"
#include "dynamic_keymap.h"
#include "eeconfig.h"
#include "eeprom_driver.h"
#include "flash_spi.h"
#include "fnv.h"
#include "gpio.h"
#include "keycodes.h"
#include "nvm_eeconfig.h"
#include "nvm_eeprom_eeconfig_internal.h"
#include "nvm_eeprom_via_internal.h"
#include "qmk_settings.h"
#include "spi_master.h"
#include "timer.h"
#include "via.h"

#include <string.h>

enum {
    SETTINGS_BASE        = 0x0F0000,
    SLOT_COUNT           = 2,
    SLOT_SIZE            = 4 * EXTERNAL_FLASH_SECTOR_SIZE,
    SETTINGS_REGION_SIZE = EXTERNAL_FLASH_SECTOR_SIZE + SLOT_COUNT * SLOT_SIZE,
    SAVE_DELAY_MS        = 1000,
    V9_LAYER_COUNT       = 8,
    V9_EEPROM_SIZE       = RULE60_LEGACY_EEPROM_SIZE + (V9_LAYER_COUNT - RULE60_LEGACY_LAYER_COUNT) * MATRIX_ROWS * MATRIX_COLS * 2,
    OLD_VIAL_ENTRY_COUNT = 32,
    OLD_SLOT_SIZE        = 2 * EXTERNAL_FLASH_SECTOR_SIZE,
};

enum storage_status {
    STORAGE_UNAVAILABLE,
    STORAGE_READY,
    STORAGE_OCCUPIED,
    STORAGE_IO_ERROR,
};

typedef struct {
    uint32_t magic;
    uint32_t generation;
    uint32_t checksum;
} snapshot_header_t;

static const uint8_t expected_jedec_id[] = {0x85, 0x60, 0x14};
static const uint8_t owner_signature[] = {'R', 'u', 'l', 'e', '6', '0', ' ', '6', '0', '9', '5', ' ', 'V', 'i', 'a', 'l', 1};
static const uint32_t legacy_snapshot_magic = 0x31564B52;
static const uint32_t v9_snapshot_magic = 0x32564B52;
static const uint32_t snapshot_magic = 0x33564B52;

_Static_assert(SETTINGS_BASE >= 0x10000 && SETTINGS_BASE % EXTERNAL_FLASH_SECTOR_SIZE == 0, "Settings must be outside the stock erase block");
_Static_assert(SETTINGS_BASE + SETTINGS_REGION_SIZE < EXTERNAL_FLASH_SIZE, "Settings must fit on the SPI flash");
_Static_assert(EEPROM_SIZE + EXTERNAL_FLASH_PAGE_SIZE <= SLOT_SIZE, "A settings slot must fit a complete EEPROM image and its header");
_Static_assert(sizeof(snapshot_header_t) <= EXTERNAL_FLASH_PAGE_SIZE, "The snapshot header must fit on one page");
_Static_assert(VIAL_TAP_DANCE_ENTRIES <= 128, "Vial GUI supports at most 128 tap dances");
_Static_assert(VIAL_COMBO_ENTRIES <= 128, "Vial GUI supports at most 128 combos");
_Static_assert(VIAL_KEY_OVERRIDE_ENTRIES <= 128, "Vial GUI supports at most 128 key overrides");
_Static_assert(VIAL_ALT_REPEAT_KEY_ENTRIES <= 128, "Vial GUI supports at most 128 alternate repeat keys");
_Static_assert(DYNAMIC_KEYMAP_MACRO_COUNT <= 128, "Vial keycodes support at most 128 macros");
_Static_assert(VIAL_TAP_DANCE_ENTRIES >= OLD_VIAL_ENTRY_COUNT, "Migration requires all old tap dance entries");
_Static_assert(VIAL_COMBO_ENTRIES >= OLD_VIAL_ENTRY_COUNT, "Migration requires all old combo entries");
_Static_assert(VIAL_KEY_OVERRIDE_ENTRIES >= OLD_VIAL_ENTRY_COUNT, "Migration requires all old key override entries");
_Static_assert(VIAL_ALT_REPEAT_KEY_ENTRIES >= OLD_VIAL_ENTRY_COUNT, "Migration requires all old alternate repeat key entries");

static uint8_t settings[EEPROM_SIZE];
static uint8_t jedec_id[sizeof(expected_jedec_id)];
static enum storage_status status;
static bool owned;
static int8_t active_slot = -1;
static uint32_t generation;
static bool dirty;
static uint32_t last_change;

static void mark_dirty(void) {
    dirty = true;
    last_change = timer_read32();
}

static uint32_t slot_address(uint8_t slot) {
    return SETTINGS_BASE + EXTERNAL_FLASH_SECTOR_SIZE + slot * SLOT_SIZE;
}

static uint32_t old_slot_address(uint8_t slot) {
    return SETTINGS_BASE + EXTERNAL_FLASH_SECTOR_SIZE + slot * OLD_SLOT_SIZE;
}

static bool read_jedec_id(void) {
    const uint8_t command = 0x9F;
    if (!spi_start(EXTERNAL_FLASH_SPI_SLAVE_SELECT_PIN, EXTERNAL_FLASH_SPI_LSBFIRST, EXTERNAL_FLASH_SPI_MODE, EXTERNAL_FLASH_SPI_CLOCK_DIVISOR)) {
        return false;
    }
    bool success = spi_transmit(&command, sizeof(command)) == SPI_STATUS_SUCCESS && spi_receive(jedec_id, sizeof(jedec_id)) == SPI_STATUS_SUCCESS;
    spi_stop();
    return success;
}

static enum storage_status check_blank_region(void) {
    uint8_t page[EXTERNAL_FLASH_PAGE_SIZE];
    for (uint32_t offset = 0; offset < SETTINGS_REGION_SIZE; offset += sizeof(page)) {
        if (flash_read_range(SETTINGS_BASE + offset, page, sizeof(page)) != FLASH_STATUS_SUCCESS) {
            return STORAGE_IO_ERROR;
        }
        for (size_t index = 0; index < sizeof(page); index++) {
            if (page[index] != 0xFF) {
                return STORAGE_OCCUPIED;
            }
        }
    }
    return STORAGE_READY;
}

static uint32_t snapshot_checksum(uint32_t sequence, size_t length) {
    return fnv_32a_buf(settings, length, fnv_32a_buf(&sequence, sizeof(sequence), FNV1_32A_INIT));
}

static bool recognized_snapshot(const snapshot_header_t *header) {
    return header->magic == snapshot_magic || header->magic == v9_snapshot_magic || header->magic == legacy_snapshot_magic;
}

static bool settings_payload_enabled(void) {
    static const uint8_t invalid_via_magic[] = {0xFF, 0xFF, 0xFF};
    return nvm_eeconfig_is_enabled() && memcmp(settings + VIA_EEPROM_MAGIC_ADDR, invalid_via_magic, sizeof(invalid_via_magic)) != 0;
}

static void upgrade_settings(uint8_t source_layers, size_t source_size) {
    if (!settings_payload_enabled()) {
        memset(settings, 0, sizeof(settings));
        return;
    }

    size_t source_keymap_end   = VIA_EEPROM_CONFIG_END + source_layers * MATRIX_ROWS * MATRIX_COLS * 2;
    size_t target_keymap_end   = VIA_EEPROM_CONFIG_END + DYNAMIC_KEYMAP_LAYER_COUNT * MATRIX_ROWS * MATRIX_COLS * 2;
    size_t source_tap_dance    = source_keymap_end + sizeof(qmk_settings_t);
    size_t source_combo        = source_tap_dance + OLD_VIAL_ENTRY_COUNT * sizeof(vial_tap_dance_entry_t);
    size_t source_key_override = source_combo + OLD_VIAL_ENTRY_COUNT * sizeof(vial_combo_entry_t);
    size_t source_alt_repeat   = source_key_override + OLD_VIAL_ENTRY_COUNT * sizeof(vial_key_override_entry_t);
    size_t source_macro        = source_alt_repeat + OLD_VIAL_ENTRY_COUNT * sizeof(vial_alt_repeat_key_entry_t);
    size_t target_tap_dance    = target_keymap_end + sizeof(qmk_settings_t);
    size_t target_combo        = target_tap_dance + VIAL_TAP_DANCE_ENTRIES * sizeof(vial_tap_dance_entry_t);
    size_t target_key_override = target_combo + VIAL_COMBO_ENTRIES * sizeof(vial_combo_entry_t);
    size_t target_alt_repeat   = target_key_override + VIAL_KEY_OVERRIDE_ENTRIES * sizeof(vial_key_override_entry_t);
    size_t target_macro        = target_alt_repeat + VIAL_ALT_REPEAT_KEY_ENTRIES * sizeof(vial_alt_repeat_key_entry_t);
    if (source_macro > source_size || target_macro > sizeof(settings) || source_size - source_macro > sizeof(settings) - target_macro) {
        memset(settings, 0, sizeof(settings));
        return;
    }
    size_t source_macro_size = source_size - source_macro;

    /* Move from the end backwards so source ranges are not overwritten. */
    memmove(settings + target_macro, settings + source_macro, source_macro_size);
    memmove(settings + target_alt_repeat, settings + source_alt_repeat, OLD_VIAL_ENTRY_COUNT * sizeof(vial_alt_repeat_key_entry_t));
    memmove(settings + target_key_override, settings + source_key_override, OLD_VIAL_ENTRY_COUNT * sizeof(vial_key_override_entry_t));
    memmove(settings + target_combo, settings + source_combo, OLD_VIAL_ENTRY_COUNT * sizeof(vial_combo_entry_t));
    memmove(settings + target_tap_dance, settings + source_tap_dance, OLD_VIAL_ENTRY_COUNT * sizeof(vial_tap_dance_entry_t));
    memmove(settings + target_keymap_end, settings + source_keymap_end, sizeof(qmk_settings_t));

    memset(settings + target_tap_dance + OLD_VIAL_ENTRY_COUNT * sizeof(vial_tap_dance_entry_t), 0, (VIAL_TAP_DANCE_ENTRIES - OLD_VIAL_ENTRY_COUNT) * sizeof(vial_tap_dance_entry_t));
    memset(settings + target_combo + OLD_VIAL_ENTRY_COUNT * sizeof(vial_combo_entry_t), 0, (VIAL_COMBO_ENTRIES - OLD_VIAL_ENTRY_COUNT) * sizeof(vial_combo_entry_t));
    memset(settings + target_key_override + OLD_VIAL_ENTRY_COUNT * sizeof(vial_key_override_entry_t), 0, (VIAL_KEY_OVERRIDE_ENTRIES - OLD_VIAL_ENTRY_COUNT) * sizeof(vial_key_override_entry_t));
    memset(settings + target_alt_repeat + OLD_VIAL_ENTRY_COUNT * sizeof(vial_alt_repeat_key_entry_t), 0, (VIAL_ALT_REPEAT_KEY_ENTRIES - OLD_VIAL_ENTRY_COUNT) * sizeof(vial_alt_repeat_key_entry_t));

    for (uint8_t layer = source_layers; layer < DYNAMIC_KEYMAP_LAYER_COUNT; layer++) {
        for (uint8_t row = 0; row < MATRIX_ROWS; row++) {
            for (uint8_t col = 0; col < MATRIX_COLS; col++) {
                dynamic_keymap_set_keycode(layer, row, col, KC_TRNS);
            }
        }
    }
    via_eeprom_set_valid(true);
    mark_dirty();
}

static bool load_snapshot(uint32_t address, int8_t slot, const snapshot_header_t *header) {
    if (!recognized_snapshot(header)) {
        return false;
    }
    uint8_t source_layers = DYNAMIC_KEYMAP_LAYER_COUNT;
    size_t length = sizeof(settings);
    if (header->magic == legacy_snapshot_magic) {
        source_layers = RULE60_LEGACY_LAYER_COUNT;
        length = RULE60_LEGACY_EEPROM_SIZE;
    } else if (header->magic == v9_snapshot_magic) {
        source_layers = V9_LAYER_COUNT;
        length = V9_EEPROM_SIZE;
    }

    memset(settings, 0, sizeof(settings));
    if (flash_read_range(address + EXTERNAL_FLASH_PAGE_SIZE, settings, length) != FLASH_STATUS_SUCCESS) {
        status = STORAGE_IO_ERROR;
        return false;
    }
    if (snapshot_checksum(header->generation, length) != header->checksum) {
        return false;
    }
    generation = header->generation;
    if (header->magic != snapshot_magic) {
        active_slot = -1;
        upgrade_settings(source_layers, length);
    } else if (settings_payload_enabled() && !via_eeprom_is_valid()) {
        /* The current header describes the EEPROM layout for this keymap.
         * Compatible builds can have different automatically generated IDs. */
        via_eeprom_set_valid(true);
        active_slot = slot;
    } else {
        active_slot = slot;
    }
    return true;
}

void eeprom_driver_init(void) {
    gpio_write_pin_high(EXTERNAL_FLASH_SPI_SLAVE_SELECT_PIN);
    gpio_set_pin_output(EXTERNAL_FLASH_SPI_SLAVE_SELECT_PIN);
    flash_init();
    if (!read_jedec_id()) {
        status = STORAGE_IO_ERROR;
        return;
    }
    if (memcmp(jedec_id, expected_jedec_id, sizeof(jedec_id)) != 0) {
        return;
    }

    uint8_t signature[sizeof(owner_signature)];
    if (flash_read_range(SETTINGS_BASE, signature, sizeof(signature)) != FLASH_STATUS_SUCCESS) {
        status = STORAGE_IO_ERROR;
        return;
    }
    owned = memcmp(signature, owner_signature, sizeof(signature)) == 0;
    if (!owned) {
        status = check_blank_region();
        return;
    }

    struct {
        uint32_t address;
        int8_t slot;
        snapshot_header_t header;
        bool tried;
    } candidates[] = {
        {.address = slot_address(0), .slot = 0},
        {.address = slot_address(1), .slot = 1},
        {.address = old_slot_address(1), .slot = -1},
    };
    for (size_t index = 0; index < ARRAY_SIZE(candidates); index++) {
        if (flash_read_range(candidates[index].address, &candidates[index].header, sizeof(candidates[index].header)) != FLASH_STATUS_SUCCESS) {
            status = STORAGE_IO_ERROR;
            return;
        }
    }

    status = STORAGE_READY;
    for (size_t attempt = 0; attempt < ARRAY_SIZE(candidates); attempt++) {
        int8_t newest = -1;
        for (size_t index = 0; index < ARRAY_SIZE(candidates); index++) {
            if (candidates[index].tried || !recognized_snapshot(&candidates[index].header)) {
                continue;
            }
            if (newest < 0) {
                newest = index;
                continue;
            }
            uint32_t difference = candidates[index].header.generation - candidates[newest].header.generation;
            if (difference && difference < 0x80000000u) {
                newest = index;
            }
        }
        if (newest < 0) {
            break;
        }
        candidates[newest].tried = true;
        if (load_snapshot(candidates[newest].address, candidates[newest].slot, &candidates[newest].header)) {
            return;
        }
    }
    memset(settings, 0, sizeof(settings));
}

static bool claim_region(void) {
    uint8_t signature[sizeof(owner_signature)];
    if (flash_write_range(SETTINGS_BASE, owner_signature, sizeof(owner_signature)) != FLASH_STATUS_SUCCESS ||
        flash_read_range(SETTINGS_BASE, signature, sizeof(signature)) != FLASH_STATUS_SUCCESS ||
        memcmp(signature, owner_signature, sizeof(signature)) != 0) {
        return false;
    }
    owned = true;
    return true;
}

static bool save_snapshot(uint8_t slot) {
    uint32_t address = slot_address(slot);
    for (uint32_t offset = 0; offset < SLOT_SIZE; offset += EXTERNAL_FLASH_SECTOR_SIZE) {
        if (flash_erase_sector(address + offset) != FLASH_STATUS_SUCCESS) {
            return false;
        }
    }

    uint32_t payload = address + EXTERNAL_FLASH_PAGE_SIZE;
    if (flash_write_range(payload, settings, sizeof(settings)) != FLASH_STATUS_SUCCESS) {
        return false;
    }

    /* Verify the payload before publishing a header that makes the slot readable. */
    uint8_t page[EXTERNAL_FLASH_PAGE_SIZE];
    for (size_t offset = 0; offset < sizeof(settings); offset += sizeof(page)) {
        size_t length = sizeof(settings) - offset;
        if (length > sizeof(page)) {
            length = sizeof(page);
        }
        if (flash_read_range(payload + offset, page, length) != FLASH_STATUS_SUCCESS || memcmp(page, settings + offset, length) != 0) {
            return false;
        }
    }

    uint32_t sequence = generation + 1;
    snapshot_header_t header = {.magic = snapshot_magic, .generation = sequence, .checksum = snapshot_checksum(sequence, sizeof(settings))};
    snapshot_header_t verified;
    if (flash_write_range(address, &header, sizeof(header)) != FLASH_STATUS_SUCCESS ||
        flash_read_range(address, &verified, sizeof(verified)) != FLASH_STATUS_SUCCESS || memcmp(&header, &verified, sizeof(header)) != 0) {
        return false;
    }
    generation = sequence;
    active_slot = slot;
    return true;
}

static void flush_settings(void) {
    if (!dirty || status != STORAGE_READY) {
        return;
    }
    uint8_t target = active_slot == 0 ? 1 : 0;
    if ((!owned && !claim_region()) || !save_snapshot(target)) {
        status = STORAGE_IO_ERROR;
        return;
    }
    dirty = false;
}

void eeprom_driver_erase(void) {
    memset(settings, 0, sizeof(settings));
    mark_dirty();
}

static size_t clamped_length(uintptr_t offset, size_t length) {
    if (offset >= sizeof(settings)) {
        return 0;
    }
    size_t available = sizeof(settings) - offset;
    return length < available ? length : available;
}

void eeprom_read_block(void *buffer, const void *address, size_t length) {
    uintptr_t offset = (uintptr_t)address;
    size_t copied = clamped_length(offset, length);
    if (copied) {
        memcpy(buffer, settings + offset, copied);
    }
    if (copied < length) {
        memset((uint8_t *)buffer + copied, 0, length - copied);
    }
}

void eeprom_write_block(const void *buffer, void *address, size_t length) {
    uintptr_t offset = (uintptr_t)address;
    length = clamped_length(offset, length);
    if (length && memcmp(settings + offset, buffer, length) != 0) {
        memcpy(settings + offset, buffer, length);
        mark_dirty();
    }
}

void settings_storage_finish_startup(void) {
    if (!owned) {
        /* A pristine chip remains read-only until the first real settings change. */
        dirty = false;
    }
}

void settings_storage_task(void) {
    if (dirty && timer_elapsed32(last_change) >= SAVE_DELAY_MS) {
        flush_settings();
    }
}

bool settings_storage_save_pending(void) {
    return dirty && status == STORAGE_READY;
}

void settings_storage_report(uint8_t *report) {
    report[0] = status;
    memcpy(report + 1, jedec_id, sizeof(jedec_id));
    report[4] = dirty;
}

void bootmagic_reset_eeprom(void) {
    eeconfig_disable();
    flush_settings();
}

bool shutdown_user(bool jump_to_bootloader) {
    (void)jump_to_bootloader;
    flush_settings();
    return true;
}

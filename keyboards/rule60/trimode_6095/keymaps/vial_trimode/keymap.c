/* SPDX-License-Identifier: GPL-2.0-or-later */
#include QMK_KEYBOARD_H
#include "action.h"
#include "eeconfig.h"
#include "gpio.h"
#include "host.h"
#include "indicators.h"
#include "keycode_config.h"
#include "layer_lock.h"
#include "raw_hid.h"
#include "uart.h"
#include "usb_util.h"
#include "via.h"
#include "vial.h"
#include "wait.h"
#include <string.h>

#ifdef RGBLIGHT_ENABLE
#    include "rgblight.h"
#endif
#ifdef RULE60_PERSISTENT_SETTINGS
#    include "settings_storage.h"
#endif
#ifdef RULE60_DEEP_SLEEP
#    include "stop_mode.h"
#endif

enum custom_keycodes {
    RULE60_USB = QK_KB_0,
    RULE60_2G4,
    RULE60_BT1,
    RULE60_BT2,
    RULE60_BT3,
    RULE60_OS,
    RULE60_RESET,
};

#include "stock_keymap.h"

/* UART format shared by the stock 6095 and the Bridge75 reference.
 * https://github.com/emolitor/WestberryTech-WB32/blob/main/docs/wireless/ch582f-protocol.md
 */
enum radio_command {
    RADIO_KEYBOARD = 0xA1,
    RADIO_NKRO = 0xA2,
    RADIO_CONSUMER = 0xA3,
    RADIO_SYSTEM = 0xA4,
    RADIO_CONTROL = 0xA6,
    RADIO_MOUSE = 0xA8,
    RADIO_BT_NAME = 0xA9,
    RADIO_RAW_TX = 0x91,
    RADIO_RAW_RX = 0x81,
    RADIO_INDICATOR = 0x5A,
    RADIO_CONNECTION = 0x5B,
    RADIO_BATTERY = 0x5C,
    RADIO_VERSION = 0x5D,
    RADIO_HOST_STATE = 0x60,
    RADIO_ACK = 0x61,
};

enum {
    PAIR = 0x51,
    CLEAR_PAIRING = 0x52,
    GET_BATTERY = 0x53,
    GET_VERSION = 0x70,
    QUEUE_CAPACITY = 64,
    CONTROL_RESERVE = 6,
    SYNC_FRAME_COUNT = 5,
    RADIO_NKRO_BYTES = 14,
    ACK_TIMEOUT_MS = 20,
    MAX_SEND_ATTEMPTS = 5,
    RX_TIMEOUT_MS = 12,
    PAIR_HOLD_MS = 3000,
    USB_STARTUP_MS = 1200,
    REPORT_DRAIN_MS = 120,
    BATTERY_POLL_MS = 30000,
    WIRELESS_IDLE_MS = 600000,
    RECONNECT_TIMEOUT_MS = 20000,
    PAIR_TIMEOUT_MS = 60000,
    RADIO_WAKE_SETTLE_MS = 200,
    WIRELESS_WAKE_GRACE_MS = 3000,
    SLEEP_SCAN_MS = 8,
    DEEP_SLEEP_DELAY_MS = 200,
};

#define RADIO_WAKE_PIN B7
#define MODE_STORAGE_TAG 0x36303900u

typedef struct {
    uint8_t bytes[VIAL_RAW_EPSIZE + 2];
    uint8_t length;
} radio_frame_t;

extern host_driver_t chibios_driver;

static enum wireless_mode mode = MODE_USB;
static radio_frame_t tx_queue[QUEUE_CAPACITY];
static uint8_t tx_head, tx_count, tx_attempts;
static uint32_t tx_time;
static bool waiting_for_ack;
static bool radio_stalled;

static radio_frame_t rx_frame;
static uint8_t rx_used;
static uint32_t rx_time;
static uint8_t radio_leds;
static uint8_t pending_indicator_control;
static uint8_t raw_request[VIAL_RAW_EPSIZE];
static uint8_t last_raw_request[VIAL_RAW_EPSIZE];
static bool raw_pending;
static bool last_raw_request_valid;
static bool last_raw_request_duplicate_suppressed;
static bool replying_to_radio;
static uint16_t raw_requests, raw_replies, raw_acks, radio_timeouts;
#ifdef RULE60_DEEP_SLEEP
static uint32_t radio_idle_at;
static uint16_t stop_entries;
static uint8_t last_stop_events;
#endif

static uint8_t latest_keys[8];
static uint8_t latest_nkro[RADIO_NKRO_BYTES];
static uint8_t latest_consumer[2];
static uint8_t latest_system;
static uint8_t latest_mouse_buttons;
static bool reports_need_sync;
static bool radio_connected;
static bool radio_pairing;
static bool bluetooth_pair_on_reject;
static bool reconnect_on_key;
static bool radio_asleep;
static bool radio_settling;
static bool wake_pending;
static uint32_t radio_resumed_at;
static uint32_t wake_started;
static uint32_t wireless_idle_since;
static uint32_t link_since;
static uint32_t last_battery_poll;
static uint8_t battery_level = UINT8_MAX;

static bool startup_pending = true;
static uint32_t startup_time;
static enum wireless_mode held_mode;
static uint32_t mode_pressed_at;
static bool reset_held;
static uint32_t reset_pressed_at;
static keypos_t reset_key;

static void receive_task(void);
static void transmit_task(void);
static void wake_radio(void);

static bool raw_request_allows_repeat(const uint8_t *data) {
    return (data[0] == id_get_keyboard_value && data[1] == id_switch_matrix_state) ||
           (data[0] == id_vial_prefix &&
            (data[1] == vial_get_unlock_status || data[1] == vial_unlock_poll));
}

static uint8_t checksum(const uint8_t *data, uint8_t length) {
    uint8_t sum = 0;
    for (uint8_t index = 0; index < length; index++) {
        sum += data[index];
    }
    return sum;
}

static bool queue_frame(uint8_t command, const uint8_t *payload, uint8_t length) {
    if (tx_count == QUEUE_CAPACITY || length > VIAL_RAW_EPSIZE) {
        return false;
    }
    radio_frame_t *frame = &tx_queue[(tx_head + tx_count) % QUEUE_CAPACITY];
    frame->bytes[0] = command;
    memcpy(frame->bytes + 1, payload, length);
    frame->bytes[length + 1] = checksum(frame->bytes, length + 1);
    frame->length = length + 2;
    tx_count++;
    return true;
}

static bool start_bluetooth_pairing(void) {
    if (radio_pairing) {
        return true;
    }
    const uint8_t command = PAIR;
    if (!queue_frame(RADIO_CONTROL, &command, sizeof(command))) {
        return false;
    }
    radio_pairing = true;
    radio_connected = false;
    bluetooth_pair_on_reject = false;
    reconnect_on_key = false;
    radio_leds = 0;
    pending_indicator_control = PAIR;
    link_since = timer_read32();
    indicators_select_mode(mode, true, true);
    return true;
}

static bool reserve_reports(uint8_t count) {
    uint32_t started = timer_read32();
    bool waiting_for_link = wake_pending;
    /* Macros can emit many reports synchronously between housekeeping calls. */
    while (tx_count + count > QUEUE_CAPACITY - CONTROL_RESERVE && !radio_stalled &&
           (wake_pending || timer_elapsed32(started) < REPORT_DRAIN_MS)) {
        receive_task();
        transmit_task();
        if (waiting_for_link && !wake_pending) {
            waiting_for_link = false;
            started = timer_read32();
        }
        wait_ms(1);
    }
    if (radio_stalled && !tx_count) {
        return true; // Send a probe when the user types again.
    }
    if (reports_need_sync || tx_count + count > QUEUE_CAPACITY - CONTROL_RESERVE) {
        reports_need_sync = true;
        return false;
    }
    return true;
}

static void queue_report(uint8_t command, const uint8_t *payload, uint8_t length) {
    if (reserve_reports(1)) {
        queue_frame(command, payload, length);
    }
}

static bool is_input_report(uint8_t command) {
    return (command >= RADIO_KEYBOARD && command <= RADIO_SYSTEM) || command == RADIO_MOUSE;
}

static void queue_input_state(void) {
    const uint8_t mouse[] = {latest_mouse_buttons, 0, 0, 0, 0};
    queue_frame(RADIO_KEYBOARD, latest_keys, sizeof(latest_keys));
    queue_frame(RADIO_NKRO, latest_nkro, sizeof(latest_nkro));
    queue_frame(RADIO_CONSUMER, latest_consumer, sizeof(latest_consumer));
    queue_frame(RADIO_SYSTEM, &latest_system, sizeof(latest_system));
    queue_frame(RADIO_MOUSE, mouse, sizeof(mouse));
}

static void pop_frame(void) {
    tx_head = (tx_head + 1) % QUEUE_CAPACITY;
    tx_count--;
    tx_attempts = 0;
    waiting_for_ack = false;
}

static void transmit_task(void) {
    if (radio_asleep) {
        return;
    }
    if (radio_settling) {
        if (timer_elapsed32(radio_resumed_at) < RADIO_WAKE_SETTLE_MS) {
            return;
        }
        radio_settling = false;
    }
    if (wake_pending && timer_elapsed32(wake_started) >= WIRELESS_WAKE_GRACE_MS) {
        wake_pending = false;
    }
    if (reports_need_sync && !radio_stalled && !wake_pending && mode != MODE_USB && tx_count <= QUEUE_CAPACITY - CONTROL_RESERVE - SYNC_FRAME_COUNT) {
        queue_input_state();
        reports_need_sync = false;
    }
    if (!tx_count) {
        return;
    }
    if (waiting_for_ack) {
        if (timer_elapsed32(tx_time) < ACK_TIMEOUT_MS) {
            return;
        }
        if (tx_queue[tx_head].bytes[0] == RADIO_RAW_TX) {
            /* This module commits a 0x91 response only after another valid
             * command frame arrives, but it does not ACK 0x91. Querying the
             * module version is side-effect free and flushes the response.
             */
            static const uint8_t delimiter[] = {
                RADIO_CONTROL,
                GET_VERSION,
                (uint8_t)(RADIO_CONTROL + GET_VERSION),
            };
            uart_transmit(delimiter, sizeof(delimiter));
            pop_frame();
            return;
        }
    }
    if (tx_attempts == MAX_SEND_ATTEMPTS) {
        radio_timeouts++;
        radio_stalled = true;
        if (is_input_report(tx_queue[tx_head].bytes[0])) {
            reports_need_sync = true;
        }
        pop_frame();
        while (tx_count && reports_need_sync && is_input_report(tx_queue[tx_head].bytes[0])) {
            pop_frame();
        }
        return;
    }
    radio_frame_t *frame = &tx_queue[tx_head];
    if (wake_pending && is_input_report(frame->bytes[0])) {
        return;
    }
    if (frame->bytes[0] == RADIO_CONTROL && frame->bytes[1] == pending_indicator_control) {
        pending_indicator_control = 0;
    }
    uart_transmit(frame->bytes, frame->length);
    tx_time = timer_read32();
    tx_attempts++;
    waiting_for_ack = true;
}

static void handle_frame(void) {
    static const uint8_t ack[] = {RADIO_ACK, 0x0D, 0x0A};
    uint8_t *data = rx_frame.bytes;
    uint8_t length = rx_frame.length;
    if (data[0] == RADIO_ACK) {
        if (waiting_for_ack && memcmp(data, ack, sizeof(ack)) == 0) {
            radio_stalled = false;
            if (tx_queue[tx_head].bytes[0] == RADIO_RAW_TX) {
                raw_acks++;
            }
            pop_frame();
        }
        return;
    }
    if (checksum(data, length - 1) != data[length - 1]) {
        return;
    }
    if (data[0] == RADIO_RAW_RX && raw_pending) {
        return; // One request is processed at a time. Let the module retry.
    }
    uart_transmit(ack, sizeof(ack));
    if (data[0] == RADIO_RAW_RX && mode != MODE_USB && !radio_asleep) {
        bool duplicate = last_raw_request_valid &&
                         memcmp(last_raw_request, data + 1, sizeof(last_raw_request)) == 0;
        if (duplicate && !last_raw_request_duplicate_suppressed &&
            !raw_request_allows_repeat(data + 1)) {
            last_raw_request_duplicate_suppressed = true;
            raw_requests++;
            wireless_idle_since = timer_read32();
            return;
        }
        if (!duplicate) {
            memcpy(last_raw_request, data + 1, sizeof(last_raw_request));
        }
        last_raw_request_valid = true;
        last_raw_request_duplicate_suppressed = false;
    }
    if (data[0] == RADIO_INDICATOR) {
        radio_leds = data[1];
    } else if (data[0] == RADIO_CONNECTION && mode != MODE_USB && !pending_indicator_control && !radio_asleep) {
        switch (data[1]) {
            case RADIO_CONNECTED:
                if (!radio_connected) {
                    last_battery_poll = timer_read32() - BATTERY_POLL_MS;
                }
                radio_connected = true;
                radio_pairing = false;
                bluetooth_pair_on_reject = false;
                reconnect_on_key = false;
                wake_pending = false;
                radio_stalled = false;
                break;
            case RADIO_PAIRING:
                if (!radio_pairing) {
                    link_since = timer_read32();
                }
                radio_pairing = true;
                bluetooth_pair_on_reject = false;
                radio_connected = false;
                radio_leds = 0;
                break;
            case RADIO_DISCONNECTED:
            case RADIO_RECONNECTING:
                if (radio_connected) {
                    link_since = timer_read32();
                    reconnect_on_key = true;
                }
                radio_connected = false;
                radio_leds = 0;
                break;
            case RADIO_REJECTED:
                /* 0822 answers a rejected slot selection with a pairing
                 * request (its CH582F status handler at 0x0800AB28). */
                if (mode >= MODE_BT1 && (radio_pairing || (bluetooth_pair_on_reject && start_bluetooth_pairing()))) {
                    return;
                }
                if (radio_connected) {
                    link_since = timer_read32();
                    reconnect_on_key = true;
                }
                radio_connected = false;
                radio_leds = 0;
                break;
        }
        indicators_radio_status(data[1]);
    } else if (data[0] == RADIO_BATTERY && data[1] <= 100) {
        battery_level = data[1];
        indicators_set_battery(battery_level);
    } else if (data[0] == RADIO_HOST_STATE && data[1] == 1 && radio_asleep) {
        wake_radio();
    } else if (data[0] == RADIO_RAW_RX && mode != MODE_USB && !radio_asleep) {
        raw_requests++;
        wireless_idle_since = timer_read32();
        memcpy(raw_request, data + 1, sizeof(raw_request));
        raw_pending = true;
    }
}

static void process_radio_raw(void) {
    if (!raw_pending || tx_count > QUEUE_CAPACITY - 2) {
        return;
    }
    const uint8_t command = GET_VERSION;
    if (!queue_frame(RADIO_CONTROL, &command, sizeof(command))) {
        return;
    }
    replying_to_radio = true;
    raw_hid_receive(raw_request, sizeof(raw_request));
    replying_to_radio = false;
    raw_pending = false;
}

static void receive_task(void) {
    if (rx_used && timer_elapsed32(rx_time) >= RX_TIMEOUT_MS) {
        rx_used = 0;
    }
    for (uint8_t budget = 0; budget < 64 && uart_available(); budget++) {
        uint8_t byte = uart_read();
        if (!rx_used) {
            switch (byte) {
                case RADIO_ACK:
                case RADIO_INDICATOR:
                case RADIO_CONNECTION:
                case RADIO_BATTERY:
                case RADIO_VERSION:
                case RADIO_HOST_STATE:
                    rx_frame.length = 3;
                    break;
                case RADIO_RAW_RX:
                    rx_frame.length = VIAL_RAW_EPSIZE + 2;
                    break;
                default:
                    continue;
            }
        }
        rx_frame.bytes[rx_used++] = byte;
        rx_time = timer_read32();
        if (rx_used == rx_frame.length) {
            rx_used = 0;
            handle_frame();
        }
    }
}

static uint8_t keyboard_leds(void) {
    return mode == MODE_USB ? chibios_driver.keyboard_leds() : radio_leds;
}

static void route_keyboard(report_keyboard_t *report) {
    if (mode == MODE_USB) {
        chibios_driver.send_keyboard(report);
        return;
    }
    static const uint8_t empty_nkro[RADIO_NKRO_BYTES];
    bool clear_nkro = memcmp(latest_nkro, empty_nkro, sizeof(latest_nkro)) != 0;
    latest_keys[0] = report->mods;
    memcpy(latest_keys + 2, report->keys, sizeof(report->keys));
    memset(latest_nkro, 0, sizeof(latest_nkro));
    if (reserve_reports(clear_nkro ? 2 : 1)) {
        queue_frame(RADIO_KEYBOARD, latest_keys, sizeof(latest_keys));
        if (clear_nkro) {
            queue_frame(RADIO_NKRO, latest_nkro, sizeof(latest_nkro));
        }
    }
}

static bool nkro_has_key(const report_nkro_t *report, uint8_t code) {
    return report->bits[code / 8] & (1u << (code % 8));
}

static void route_nkro(report_nkro_t *report) {
    if (mode == MODE_USB) {
        chibios_driver.send_nkro(report);
        return;
    }
    /* CH582F takes six usage codes followed by a 14-byte overflow bitmap. */
    uint8_t overflow[RADIO_NKRO_BYTES] = {0};
    uint8_t *keys = latest_keys + 2;
    latest_keys[0] = report->mods;
    for (uint8_t index = 0; index < KEYBOARD_REPORT_KEYS; index++) {
        if (keys[index] && (keys[index] >= NKRO_REPORT_BITS * 8 || !nkro_has_key(report, keys[index]))) {
            keys[index] = 0;
        }
    }
    for (uint8_t code = 1; code < NKRO_REPORT_BITS * 8; code++) {
        if (!nkro_has_key(report, code) || memchr(keys, code, KEYBOARD_REPORT_KEYS)) {
            continue;
        }
        uint8_t *slot = memchr(keys, 0, KEYBOARD_REPORT_KEYS);
        if (slot) {
            *slot = code;
        } else if (code < RADIO_NKRO_BYTES * 8) {
            overflow[code / 8] |= 1u << (code % 8);
        }
    }
    static const uint8_t empty_nkro[RADIO_NKRO_BYTES];
    bool send_overflow = memcmp(overflow, empty_nkro, sizeof(overflow)) != 0 || memcmp(overflow, latest_nkro, sizeof(overflow)) != 0;
    memcpy(latest_nkro, overflow, sizeof(latest_nkro));
    if (reserve_reports(send_overflow ? 2 : 1)) {
        queue_frame(RADIO_KEYBOARD, latest_keys, sizeof(latest_keys));
        if (send_overflow) {
            queue_frame(RADIO_NKRO, latest_nkro, sizeof(latest_nkro));
        }
    }
}

static void route_mouse(report_mouse_t *report) {
    if (mode == MODE_USB) {
        chibios_driver.send_mouse(report);
        return;
    }
    latest_mouse_buttons = report->buttons;
    const uint8_t payload[] = {report->buttons, report->x, report->y, report->v, report->h};
    queue_report(RADIO_MOUSE, payload, sizeof(payload));
}

static void route_extra(report_extra_t *report) {
    if (mode == MODE_USB) {
        chibios_driver.send_extra(report);
        return;
    }
    if (report->report_id == REPORT_ID_SYSTEM) {
        uint16_t usage = report->usage;
        latest_system = usage >= 0x81 && usage <= 0x83 ? 1u << (usage - 0x81) : 0;
        queue_report(RADIO_SYSTEM, &latest_system, sizeof(latest_system));
    } else if (report->report_id == REPORT_ID_CONSUMER) {
        latest_consumer[0] = report->usage;
        latest_consumer[1] = report->usage >> 8;
        queue_report(RADIO_CONSUMER, latest_consumer, sizeof(latest_consumer));
    }
}

static void route_raw(uint8_t *data, uint8_t length) {
    if (replying_to_radio) {
        if (length == VIAL_RAW_EPSIZE && queue_frame(RADIO_RAW_TX, data, length)) {
            raw_replies++;
        }
    } else {
        chibios_driver.send_raw_hid(data, length);
    }
}

void raw_hid_receive_kb(uint8_t *data, uint8_t length) {
    static const uint8_t query[] = {0x70, '6', '0', '9', '5'};
    if (!length) {
        return;
    }
    if (length != VIAL_RAW_EPSIZE || memcmp(data, query, sizeof(query)) != 0) {
        data[0] = id_unhandled;
        return;
    }

    // Keep the host's four-byte nonce at offsets 28–31 for path verification.
    memset(data + sizeof(query), 0, 28 - sizeof(query));
    data[5] = 4;
    data[6] = mode;
    const uint16_t counters[] = {raw_requests, raw_replies, raw_acks, radio_timeouts};
    for (uint8_t index = 0; index < ARRAY_SIZE(counters); index++) {
        data[7 + index * 2] = counters[index] >> 8;
        data[8 + index * 2] = counters[index];
    }
#ifdef RULE60_PERSISTENT_SETTINGS
    settings_storage_report(data + 15);
#endif
    data[20] = battery_level;
    data[21] = radio_asleep;
    data[22] = radio_connected;
    data[23] = replying_to_radio;
#ifdef RULE60_DEEP_SLEEP
    data[24] = 1;
    data[25] = last_stop_events;
    data[26] = stop_entries >> 8;
    data[27] = stop_entries;
#endif
}

static host_driver_t rule60_driver = {
    .keyboard_leds = keyboard_leds,
    .send_keyboard = route_keyboard,
    .send_nkro = route_nkro,
    .send_mouse = route_mouse,
    .send_extra = route_extra,
    .send_raw_hid = route_raw,
};

static bool valid_mode(uint8_t value) {
    return value == MODE_USB || (value >= MODE_2G4 && value <= MODE_BT3);
}

static enum wireless_mode saved_mode(bool usb_active) {
    uint32_t saved = eeconfig_read_user();
    uint8_t value = saved;
    if ((saved & 0xFFFFFF00u) == MODE_STORAGE_TAG && valid_mode(value) && (value != MODE_USB || usb_active)) {
        return value;
    }
    return usb_active ? MODE_USB : MODE_2G4;
}

static void power_on_radio(void) {
    if (radio_asleep) {
        gpio_write_pin_low(RADIO_WAKE_PIN);
        radio_asleep = false;
        radio_settling = true;
        radio_resumed_at = timer_read32();
        indicators_set_asleep(false);
    }
}

static void select_mode(enum wireless_mode next_mode, bool pair, bool manual) {
    startup_pending = false;
    power_on_radio();
    wake_pending = false;
    radio_stalled = false;
    wireless_idle_since = timer_read32();
    link_since = wireless_idle_since;

    /* Let an outstanding UART frame finish. Discard other queued reports
     * before sending the old link's releases and the new mode command.
     */
    clear_keyboard();
    tx_count = waiting_for_ack ? 1 : 0;
    reports_need_sync = false;
    memset(latest_keys, 0, sizeof(latest_keys));
    memset(latest_nkro, 0, sizeof(latest_nkro));
    memset(latest_consumer, 0, sizeof(latest_consumer));
    latest_system = 0;
    latest_mouse_buttons = 0;
    if (mode != MODE_USB) {
        queue_input_state();
    }
    mode = next_mode;
    radio_leds = 0;
    radio_connected = false;
    radio_pairing = pair;
    bluetooth_pair_on_reject = next_mode >= MODE_BT1;
    reconnect_on_key = false;
    raw_pending = false;
    last_raw_request_valid = false;
    last_raw_request_duplicate_suppressed = false;
    pending_indicator_control = pair ? PAIR : next_mode;
    indicators_select_mode(mode, pair, manual);
    if (next_mode >= MODE_BT1) {
        /* The stock module receives the name template before selecting a slot. */
        static const uint8_t name[] = {9, '6', '0', '9', '5', 'b', 'l', 'e', '-', '$'};
        queue_frame(RADIO_BT_NAME, name, sizeof(name));
    }
    uint8_t command = next_mode;
    queue_frame(RADIO_CONTROL, &command, sizeof(command));
    if (manual && eeconfig_read_user() != (MODE_STORAGE_TAG | next_mode)) {
        eeconfig_update_user(MODE_STORAGE_TAG | next_mode);
    }

    if (pair && next_mode == MODE_2G4) {
        command = CLEAR_PAIRING;
        queue_frame(RADIO_CONTROL, &command, sizeof(command));
        command = PAIR;
        queue_frame(RADIO_CONTROL, &command, sizeof(command));
    }
}

static void wake_radio(void) {
    power_on_radio();
    radio_connected = false;
    radio_pairing = false;
    reconnect_on_key = false;
    radio_stalled = false;
    wake_pending = true;
    wake_started = timer_read32();
    wireless_idle_since = wake_started;
    link_since = wake_started;
    pending_indicator_control = mode;
    indicators_select_mode(mode, false, false);
    uint8_t command = mode;
    queue_frame(RADIO_CONTROL, &command, sizeof(command));
}

static bool any_key_held(void) {
    for (uint8_t row = 0; row < MATRIX_ROWS; row++) {
        if (matrix_get_row(row)) {
            return true;
        }
    }
    return false;
}

static void wireless_power_task(bool usb_active) {
    bool usb_powered = usb_active || indicators_usb_powered();
    if (radio_asleep) {
        if (usb_powered) {
            wake_radio();
        }
        return;
    }
    if (mode == MODE_USB || startup_pending) {
        return;
    }
    if (radio_pairing && timer_elapsed32(link_since) >= PAIR_TIMEOUT_MS) {
        wake_radio();
        return;
    }
    bool idle = timer_elapsed32(wireless_idle_since) >= WIRELESS_IDLE_MS && last_input_activity_elapsed() >= WIRELESS_IDLE_MS;
    bool link_expired = !radio_connected && !radio_pairing &&
                        timer_elapsed32(link_since) >= RECONNECT_TIMEOUT_MS && last_input_activity_elapsed() >= RECONNECT_TIMEOUT_MS;
    if (!usb_powered && !tx_count && !wake_pending && !raw_pending && !rx_used &&
        (idle || link_expired) && !any_key_held()) {
        gpio_write_pin_high(RADIO_WAKE_PIN);
        radio_asleep = true;
#ifdef RULE60_DEEP_SLEEP
        radio_idle_at = timer_read32();
#endif
        radio_connected = false;
        radio_leds = 0;
        indicators_set_asleep(true);
        return;
    }
    if (radio_connected && !tx_count && timer_elapsed32(last_battery_poll) >= BATTERY_POLL_MS) {
        const uint8_t command = GET_BATTERY;
        queue_frame(RADIO_CONTROL, &command, sizeof(command));
        last_battery_poll = timer_read32();
    }
}

static void factory_reset(void) {
    bool usb_active = usb_connected_state();
    held_mode = 0;
    select_mode(usb_active ? MODE_USB : MODE_2G4, false, false);
    layer_lock_all_off();
    layer_clear();
    eeconfig_init();
    eeconfig_read_keymap(&keymap_config);
    vial_unlocked = 0;
    vial_unlock_in_progress = 0;
    vial_init();
#ifdef RGBLIGHT_ENABLE
    rgblight_reload_from_eeprom();
#endif
    indicators_factory_reset();
}

void keyboard_post_init_user(void) {
    indicators_init();
    /* PB7 releases high at idle and is driven low when the stock MCU wakes. */
    gpio_write_pin_low(RADIO_WAKE_PIN);
    gpio_set_pin_output_open_drain(RADIO_WAKE_PIN);
    uart_init(115200);
    startup_time = timer_read32();
#ifdef RULE60_PERSISTENT_SETTINGS
    settings_storage_finish_startup();
#endif
}

bool pre_process_record_user(uint16_t keycode, keyrecord_t *record) {
    if (record->event.pressed && (radio_asleep || (reconnect_on_key && !tx_count))) {
        wake_radio();
    }
    return true;
}

bool process_record_user(uint16_t keycode, keyrecord_t *record) {
    if (keycode == RULE60_OS) {
        if (record->event.pressed) {
            bool mac = !(default_layer_state & (1u << MAC_BASE));
            layer_lock_all_off();
            layer_clear();
            set_single_persistent_default_layer(mac ? MAC_BASE : WIN_BASE);
            indicators_os_mode(mac);
        }
        return false;
    }
    if (keycode == RULE60_RESET) {
        keypos_t key = record->event.key;
        if (record->event.pressed && key.row < MATRIX_ROWS && key.col < MATRIX_COLS) {
            reset_key = key;
            reset_held = true;
            reset_pressed_at = timer_read32();
        }
        return false;
    }
    if (keycode < RULE60_USB || keycode > RULE60_BT3) {
        return true;
    }

    static const enum wireless_mode modes[] = {MODE_USB, MODE_2G4, MODE_BT1, MODE_BT2, MODE_BT3};
    enum wireless_mode requested = modes[keycode - RULE60_USB];
    if (record->event.pressed) {
        held_mode = requested;
        mode_pressed_at = timer_read32();
        select_mode(requested, false, true);
    } else if (held_mode == requested) {
        held_mode = 0;
    }
    return false;
}

void housekeeping_task_user(void) {
    if (host_get_driver() != &rule60_driver) {
        host_set_driver(&rule60_driver);
    }

    bool usb_active = usb_connected_state();
    if (startup_pending && (usb_active || timer_elapsed32(startup_time) >= USB_STARTUP_MS)) {
        select_mode(saved_mode(usb_active), false, false);
    }
    if (held_mode >= MODE_2G4 && timer_elapsed32(mode_pressed_at) >= PAIR_HOLD_MS) {
        if (held_mode == MODE_2G4) {
            select_mode(held_mode, true, true);
            held_mode = 0;
        } else if (held_mode != mode || start_bluetooth_pairing()) {
            held_mode = 0;
        }
    }
    if (reset_held) {
        if (!(matrix_get_row(reset_key.row) & ((matrix_row_t)1 << reset_key.col))) {
            reset_held = false;
        } else if (timer_elapsed32(reset_pressed_at) >= PAIR_HOLD_MS) {
            reset_held = false;
            factory_reset();
        }
    }
    receive_task();
    process_radio_raw();
    wireless_power_task(usb_active);
    transmit_task();
    indicators_task(host_keyboard_led_state().caps_lock);
#ifdef RULE60_PERSISTENT_SETTINGS
    settings_storage_task();
#endif
    if (radio_asleep) {
#ifdef RULE60_DEEP_SLEEP
        bool storage_ready = true;
#    ifdef RULE60_PERSISTENT_SETTINGS
        storage_ready = !settings_storage_save_pending();
#    endif
        if (storage_ready && !rx_used && !uart_available() &&
            timer_elapsed32(radio_idle_at) >= DEEP_SLEEP_DELAY_MS) {
            last_stop_events = rule60_stop_until_activity();
            if (last_stop_events & RULE60_STOP_ENTERED) {
                stop_entries++;
            }
            wake_radio();
            return;
        }
#endif
        wait_ms(SLEEP_SCAN_MS);
    }
}

/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "indicators.h"

#include "gpio.h"
#include "timer.h"
#include "ws2812.h"
#ifdef RGBLIGHT_ENABLE
#    include "rgblight.h"
#endif

/* From 0822: PB8 uses a pull-up, PB9 is a floating input. */
#define USB_POWER_SENSE_PIN B8
#define CHARGE_STATUS_PIN B9

enum {
    CHARGE_DEBOUNCE_MS = 40,
    CHARGE_NOTICE_MS = 5000,
    USB_BLINK_STEP_MS = 200,
    USB_BLINK_DURATION_MS = 6 * USB_BLINK_STEP_MS,
    RECONNECT_BLINK_STEP_MS = 500,
    RECONNECT_DURATION_MS = 20000,
    PAIR_BLINK_STEP_MS = 200,
    PAIR_DURATION_MS = 60000,
    CONNECTED_NOTICE_MS = 3000,
    BATTERY_NOTICE_MS = 3000,
    RESET_STEP_MS = 200,
    RESET_STEPS = 9,
    LOW_BATTERY_STEP_MS = 500,
    CRITICAL_BATTERY_STEP_MS = 250,
    BRIGHTNESS = 100,
};

enum color {
    OFF,
    RED,
    GREEN,
    YELLOW,
    BLUE,
    WHITE,
};

enum pattern {
    IDLE,
    USB_BLINK,
    RECONNECT_BLINK,
    PAIR_BLINK,
    CONNECTED_NOTICE,
    BATTERY_NOTICE,
    FACTORY_RESET,
};

static enum color mode_color;
static enum color displayed_color;
static enum pattern pattern;
static uint32_t pattern_started;
static enum color os_color;
static uint32_t os_notice_started;
static uint8_t battery = UINT8_MAX;
static uint32_t low_battery_since;
static bool battery_notice_pending;
static bool radio_asleep;

static bool charge_sample;
static bool charging;
static bool charge_notice;
static uint32_t charge_changed;
static uint32_t charge_notice_started;

static void set_pattern(enum pattern next) {
    pattern = next;
    pattern_started = timer_read32();
}

void indicators_init(void) {
    gpio_set_pin_input_high(USB_POWER_SENSE_PIN);
    gpio_set_pin_input(CHARGE_STATUS_PIN);
#ifdef RGBLIGHT_ENABLE
    rgblight_set_effect_range(1, RGBLIGHT_LED_COUNT - 1);
    ws2812_set_color(0, 0, 0, 0);
#else
    gpio_write_pin_low(WS2812_DI_PIN);
    ws2812_init();
#endif
    ws2812_flush();
}

bool indicators_usb_powered(void) {
    return !gpio_read_pin(USB_POWER_SENSE_PIN);
}

static enum color battery_color(uint8_t percentage) {
    if (percentage > 100) {
        return OFF;
    }
    if (percentage >= 76) {
        return GREEN;
    }
    if (percentage >= 51) {
        return BLUE;
    }
    if (percentage >= 21) {
        return YELLOW;
    }
    return RED;
}

void indicators_set_battery(uint8_t percentage) {
    enum color previous_color = battery_color(battery);
    enum color next_color = battery_color(percentage);
    bool critical_band_changed = battery <= 100 && ((battery <= 5) != (percentage <= 5));
    if ((battery > 20 && percentage <= 20) || (battery > 5 && percentage <= 5)) {
        low_battery_since = timer_read32();
    }
    battery = percentage;
    if (!indicators_usb_powered() && (battery_notice_pending || previous_color != next_color || critical_band_changed)) {
        set_pattern(BATTERY_NOTICE);
    }
    battery_notice_pending = false;
}

void indicators_set_asleep(bool asleep) {
    radio_asleep = asleep;
#ifdef RGBLIGHT_ENABLE
    if (asleep) {
        rgblight_suspend();
    } else {
        rgblight_wakeup();
    }
#endif
}

void indicators_factory_reset(void) {
    charge_notice = false;
    os_color = OFF;
    set_pattern(FACTORY_RESET);
}

void indicators_select_mode(enum wireless_mode mode, bool pairing, bool manual) {
    if (manual) {
        charge_notice = false;
        os_color = OFF;
    }
    if (mode == MODE_USB) {
        mode_color = WHITE;
        set_pattern(manual ? USB_BLINK : IDLE);
    } else {
        mode_color = mode == MODE_2G4 ? YELLOW : BLUE;
        set_pattern(pairing ? PAIR_BLINK : RECONNECT_BLINK);
    }
}

void indicators_os_mode(bool mac) {
    os_color = mac ? WHITE : BLUE;
    os_notice_started = timer_read32();
    charge_notice = false;
}

void indicators_radio_status(enum radio_connection_status status) {
    if (pattern == FACTORY_RESET) {
        return;
    }
    switch (status) {
        case RADIO_PAIRING:
            if (pattern != PAIR_BLINK) {
                set_pattern(PAIR_BLINK);
            }
            break;
        case RADIO_CONNECTED:
            battery_notice_pending = true;
            if (pattern != CONNECTED_NOTICE) {
                set_pattern(CONNECTED_NOTICE);
            }
            break;
        case RADIO_DISCONNECTED:
            if (pattern == CONNECTED_NOTICE || pattern == BATTERY_NOTICE) {
                set_pattern(RECONNECT_BLINK);
            }
            break;
        case RADIO_RECONNECTING:
            if (pattern != RECONNECT_BLINK && pattern != PAIR_BLINK) {
                set_pattern(RECONNECT_BLINK);
            }
            break;
        case RADIO_REJECTED:
            set_pattern(IDLE);
            break;
        default:
            break;
    }
}

static bool charging_notice_active(uint32_t now) {
    bool sample = indicators_usb_powered() && !gpio_read_pin(CHARGE_STATUS_PIN);
    if (sample != charge_sample) {
        charge_sample = sample;
        charge_changed = now;
    }
    uint32_t elapsed = now - charge_changed;
    if (charge_sample != charging && elapsed >= CHARGE_DEBOUNCE_MS) {
        charging = charge_sample;
        charge_notice = charging;
        charge_notice_started = now;
    }
    if (charge_notice && now - charge_notice_started >= CHARGE_NOTICE_MS) {
        charge_notice = false;
    }
    return charge_notice;
}

static enum color indicator_color(uint32_t elapsed, bool caps_lock) {
    if (os_color != OFF) {
        uint32_t os_elapsed = timer_elapsed32(os_notice_started);
        if (os_elapsed < USB_BLINK_DURATION_MS) {
            return (os_elapsed / USB_BLINK_STEP_MS) % 2 == 0 ? os_color : OFF;
        }
        os_color = OFF;
    }
    uint32_t duration;
    uint32_t step;
    switch (pattern) {
        case USB_BLINK:
            duration = USB_BLINK_DURATION_MS;
            step = USB_BLINK_STEP_MS;
            break;
        case RECONNECT_BLINK:
            duration = RECONNECT_DURATION_MS;
            step = RECONNECT_BLINK_STEP_MS;
            break;
        case PAIR_BLINK:
            duration = PAIR_DURATION_MS;
            step = PAIR_BLINK_STEP_MS;
            break;
        case CONNECTED_NOTICE:
            duration = CONNECTED_NOTICE_MS;
            step = CONNECTED_NOTICE_MS;
            break;
        case BATTERY_NOTICE:
            if (elapsed < BATTERY_NOTICE_MS) {
                return battery_color(battery);
            }
            set_pattern(IDLE);
            duration = 0;
            step = 1;
            break;
        case FACTORY_RESET:
            if (elapsed < RESET_STEPS * RESET_STEP_MS) {
                static const enum color colors[] = {RED, GREEN, BLUE};
                return colors[(elapsed / RESET_STEP_MS) % 3];
            }
            set_pattern(IDLE);
            return caps_lock ? WHITE : OFF;
        default:
            duration = 0;
            step = 1;
            break;
    }
    if (elapsed < duration) {
        return (elapsed / step) % 2 == 0 ? mode_color : OFF;
    }
    if (!indicators_usb_powered() && battery <= 20) {
        uint32_t step = battery <= 5 ? CRITICAL_BATTERY_STEP_MS : LOW_BATTERY_STEP_MS;
        return (timer_elapsed32(low_battery_since) / step) % 2 == 0 ? RED : OFF;
    }
    return caps_lock ? WHITE : OFF;
}

void indicators_task(bool caps_lock) {
    uint32_t now = timer_read32();
    enum color color = OFF;
    if (!radio_asleep) {
        color = charging_notice_active(now) && pattern != FACTORY_RESET && os_color == OFF ? WHITE : indicator_color(now - pattern_started, caps_lock);
    }
    if (color != displayed_color) {
        uint8_t red = color == RED || color == YELLOW || color == WHITE ? BRIGHTNESS : 0;
        uint8_t green = color == GREEN || color == YELLOW || color == WHITE ? BRIGHTNESS : 0;
        uint8_t blue = color == BLUE || color == WHITE ? BRIGHTNESS : 0;
        ws2812_set_color(0, red, green, blue);
        ws2812_flush();
        displayed_color = color;
    }
}

/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

enum rule60_layer {
    WIN_BASE,
    WIN_FN,
    MAC_BASE,
    MAC_FN,
    FIRST_CUSTOM_LAYER,
};

#define RULE60_BASE_ROWS \
    { QK_GESC, KC_1,    KC_2,   KC_3,   KC_4,   KC_5,   KC_6,   KC_7,   KC_8,   KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC }, \
    { KC_TAB,  KC_Q,    KC_W,   KC_E,   KC_R,   KC_T,   KC_Y,   KC_U,   KC_I,   KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS }, \
    { KC_CAPS, KC_A,    KC_S,   KC_D,   KC_F,   KC_G,   KC_H,   KC_J,   KC_K,   KC_L,    KC_SCLN, KC_QUOT, KC_NUHS, KC_ENT  }, \
    { KC_LSFT, KC_RSFT, KC_Z,   KC_X,   KC_C,   KC_V,   KC_B,   KC_N,   KC_M,   KC_COMM, KC_DOT,  KC_SLSH, KC_UP,   KC_DEL  }

#define RULE60_FN_ROWS \
    { _______, UG_TOGG, UG_PREV, UG_NEXT, UG_SPDU, UG_SPDD, _______, _______, _______, _______, _______, _______, _______, _______ }, \
    { _______, UG_VALU, UG_VALD, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______ }, \
    { _______, _______, RULE60_BT1, RULE60_BT2, RULE60_BT3, RULE60_2G4, RULE60_USB, _______, RULE60_OS, _______, _______, _______, _______, _______ }

/* Layers 0–3 come from offset 0xB51C in 6095-4-0822.bin. */
const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    [WIN_BASE] = {
        RULE60_BASE_ROWS,
        { KC_LCTL, KC_LGUI, KC_LALT, KC_INT3, KC_SPC, KC_SPC, KC_SPC, KC_SPC, KC_NO, KC_RALT, MO(WIN_FN), KC_LEFT, KC_DOWN, KC_RGHT },
    },
    [WIN_FN] = {
        { KC_GRV, KC_F1, KC_F2, KC_F3, KC_F4, KC_F5, KC_F6, KC_F7, KC_F8, KC_F9, KC_F10, KC_F11, KC_F12, RULE60_RESET },
        RULE60_FN_ROWS,
        { _______, GU_TOGG, _______, _______, _______, _______, _______, _______, KC_NO, _______, _______, _______, _______, _______ },
    },
    [MAC_BASE] = {
        RULE60_BASE_ROWS,
        { KC_LCTL, KC_LALT, KC_LGUI, KC_INT3, KC_SPC, KC_SPC, KC_SPC, KC_SPC, KC_NO, KC_RGUI, MO(MAC_FN), KC_LEFT, KC_DOWN, KC_RGHT },
    },
    [MAC_FN] = {
        { KC_GRV, KC_BRID, KC_BRIU, KC_MCTL, KC_LPAD, _______, _______, KC_MPRV, KC_MPLY, KC_MNXT, KC_MUTE, KC_VOLD, KC_VOLU, RULE60_RESET },
        RULE60_FN_ROWS,
        { _______, _______, _______, _______, _______, _______, _______, _______, KC_NO, _______, _______, _______, _______, _______ },
    },
    [FIRST_CUSTOM_LAYER ... DYNAMIC_KEYMAP_LAYER_COUNT - 1] = {
        [0 ... MATRIX_ROWS - 1] = { [0 ... MATRIX_COLS - 1] = KC_TRNS },
    },
};

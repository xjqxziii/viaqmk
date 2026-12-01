/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "stop_mode.h"

#include "ch.h"
#include "gpio.h"
#include "hal.h"
#include "indicators.h"

static const pin_t rows[MATRIX_ROWS] = MATRIX_ROW_PINS;
static const pin_t cols[MATRIX_COLS] = MATRIX_COL_PINS;

/* WB32FQ95 EXTI[18] uses the USB line detector. PB8 (VBUS) and PC8
 * (matrix row) share EXTI[8], so use PC8 and leave PB8 available to poll. */
enum { USB_EXTI_MASK = 1u << 18 };

extern void matrix_init_pins(void);

static uint32_t select_exti_pin(pin_t pin) {
    const uint32_t pad = PAL_PAD(pin);
    const uint32_t shift = (pad % 4) * 4;
    const uint32_t port = ((uintptr_t)PAL_PORT(pin) - (uintptr_t)GPIOA) / 0x400;
    AFIO->EXTICR[pad / 4] = (AFIO->EXTICR[pad / 4] & ~(0xFu << shift)) | (port << shift);
    return 1u << pad;
}

static uint8_t active_wake_pins(void) {
    uint8_t events = indicators_usb_powered() ? RULE60_STOP_USB : 0;
    if (!gpio_read_pin(UART_RX_PIN)) {
        events |= RULE60_STOP_RADIO;
    }
    for (uint8_t row = 0; row < MATRIX_ROWS; row++) {
        if (!gpio_read_pin(rows[row])) {
            return events | RULE60_STOP_KEY;
        }
    }
    return events;
}

static void enter_lp4(void) {
    const uint32_t scr = SCB->SCR;
    const uint32_t power = PWR->CR0;
    const uint32_t power_config = PWR->CFGR;
    /* The trim register and factory nibble are used in the 0822 LP4
     * entry and exit routines at 0x0800B4D4 and 0x0800B4A0. */
    volatile uint32_t *const regulator_trim = (volatile uint32_t *)(ANCTL_BASE + 0x04);
    const volatile uint8_t *const factory_trim = (const volatile uint8_t *)0x1FFFF310u;

    PWR->CR0 = (power & 0x09u) | 0x3B004u;
    PWR->CFGR = 0x3B3u;
    PWR->ANAKEY1 = 3;
    PWR->ANAKEY2 = 12;
    if ((*regulator_trim & 0x0Fu) > 8u) {
        *regulator_trim = 8;
    }
    SCB->SCR = scr | SCB_SCR_SLEEPDEEP_Msk;
    __DSB();
    __WFI();
    __ISB();
    SCB->SCR = scr;

    *regulator_trim = *factory_trim & 0x0Fu;
    /* Let the regulator settle before restarting the PLL. */
    for (uint8_t cycle = 0; cycle < 35; cycle++) {
        __NOP();
    }
    PWR->CR0 = power;
    PWR->CFGR = power_config;
    PWR->ANAKEY1 = 0;
    PWR->ANAKEY2 = 0;
    wb32_clock_init();
}

uint8_t rule60_stop_until_activity(void) {
    chSysDisable();
    const uint32_t apb1 = RCC->APB1ENR;
    const uint32_t apb2 = RCC->APB2ENR;
    const uint32_t ahb1 = RCC->AHBENR1;
    const uint32_t ahb2 = RCC->AHBENR2;
    const uint32_t tick = SysTick->CTRL;
    SysTick->CTRL = tick & ~SysTick_CTRL_ENABLE_Msk;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;

    const uint32_t irqs_low = NVIC->ISER[0];
    const uint32_t irqs_high = NVIC->ISER[1];
    NVIC->ICER[0] = UINT32_MAX;
    NVIC->ICER[1] = UINT32_MAX;
    rccEnableEXTI();
    RCC->AHBENR1 |= RCC_AHBENR1_CRCSFMEN;
    const uint32_t imr = EXTI->IMR;
    const uint32_t emr = EXTI->EMR;
    const uint32_t rising = EXTI->RTSR;
    const uint32_t falling = EXTI->FTSR;
    uint32_t exti_ports[4];
    for (uint8_t index = 0; index < 4; index++) {
        exti_ports[index] = AFIO->EXTICR[index];
    }
    const uint32_t usb_detection = SFM->USBPSDCSR;
    const uint32_t usb_phy = ANCTL->USBPCR;
    EXTI->IMR = 0;
    EXTI->EMR = 0;

    for (uint8_t col = 0; col < MATRIX_COLS; col++) {
        gpio_write_pin_low(cols[col]);
        gpio_set_pin_output_open_drain(cols[col]);
    }
    uint32_t row_mask = 0;
    for (uint8_t row = 0; row < MATRIX_ROWS; row++) {
        gpio_set_pin_input_high(rows[row]);
        row_mask |= select_exti_pin(rows[row]);
    }
    const uint32_t uart_mask = select_exti_pin(UART_RX_PIN);
    const uint32_t wake_mask = row_mask | uart_mask | USB_EXTI_MASK;
    EXTI->RTSR = USB_EXTI_MASK;
    EXTI->FTSR = row_mask | uart_mask;
    EXTI->PR = wake_mask;
    NVIC_ClearPendingIRQ(EXTI9_5_IRQn);
    NVIC_ClearPendingIRQ(EXTI15_10_IRQn);
    NVIC_ClearPendingIRQ(USBP_WKUP_IRQn);
    NVIC_EnableIRQ(EXTI9_5_IRQn);
    NVIC_EnableIRQ(EXTI15_10_IRQn);
    NVIC_EnableIRQ(USBP_WKUP_IRQn);
    EXTI->IMR = wake_mask;
    PWR->ANAKEY1 = 3;
    PWR->ANAKEY2 = 12;
    ANCTL->USBPCR = usb_phy | ANCTL_USBPCR_DMSTEN | ANCTL_USBPCR_DPSTEN;
    PWR->ANAKEY1 = 0;
    PWR->ANAKEY2 = 0;
    SFM->USBPSDCSR = SFM_USBPSDCSR_SE0EN | SFM_USBPSDCSR_JSTATEN | SFM_USBPSDCSR_KSTATEN;

    uint8_t events = active_wake_pins();
    if (!events) {
        enter_lp4();
        events = RULE60_STOP_ENTERED;
    }
    /* The clock initializer switches APB1 while starting HSE. Restore
     * peripheral clocks before touching the retained GPIO and UART. */
    RCC->APB1ENR = apb1;
    RCC->APB2ENR = apb2;
    RCC->AHBENR1 = ahb1 | RCC_AHBENR1_CRCSFMEN;
    RCC->AHBENR2 = ahb2;
    rccEnableEXTI();
    const uint32_t pending = EXTI->PR;
    events |= (pending & row_mask) ? RULE60_STOP_KEY : 0;
    events |= (pending & uart_mask) ? RULE60_STOP_RADIO : 0;
    events |= (pending & USB_EXTI_MASK) ? RULE60_STOP_USB : 0;

    SFM->USBPSDCSR = usb_detection;
    PWR->ANAKEY1 = 3;
    PWR->ANAKEY2 = 12;
    ANCTL->USBPCR = usb_phy;
    PWR->ANAKEY1 = 0;
    PWR->ANAKEY2 = 0;
    EXTI->IMR = 0;
    EXTI->PR = wake_mask;
    EXTI->RTSR = rising;
    EXTI->FTSR = falling;
    for (uint8_t index = 0; index < 4; index++) {
        AFIO->EXTICR[index] = exti_ports[index];
    }
    EXTI->EMR = emr;
    EXTI->IMR = imr;
    RCC->APB1ENR = apb1;
    RCC->AHBENR1 = ahb1;
    matrix_init_pins();

    NVIC_DisableIRQ(EXTI9_5_IRQn);
    NVIC_DisableIRQ(EXTI15_10_IRQn);
    NVIC_DisableIRQ(USBP_WKUP_IRQn);
    NVIC_ClearPendingIRQ(EXTI9_5_IRQn);
    NVIC_ClearPendingIRQ(EXTI15_10_IRQn);
    NVIC_ClearPendingIRQ(USBP_WKUP_IRQn);
    NVIC->ISER[0] = irqs_low;
    NVIC->ISER[1] = irqs_high;
    SysTick->CTRL = tick;
    __DSB();
    chSysEnable();
    return events;
}

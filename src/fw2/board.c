// src/fw2/board.c — FreeWili 2 board bring-up (clocks, LoRa CS park, backlight GPIO).
#include "board.h"
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/vreg.h"
#include "hardware/pwm.h"

void board_init(void) {
    // Raise core voltage before overclocking; firmware runs from RAM so flash XIP
    // timing doesn't cap clk_sys. 1.25 V gives headroom for the overclock.
    vreg_set_voltage(VREG_VOLTAGE_1_25);
    sleep_ms(10);
    set_sys_clock_khz(BOARD_SYS_CLOCK_KHZ, true);

    // Re-source the peripheral clock from clk_sys so hardware SPI has a valid clock.
    // Without this the LCD shows nothing.
    uint32_t f = clock_get_hz(clk_sys);
    clock_configure(clk_peri, 0, CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLK_SYS, f, f);

    // Park the CC1101 radio's SPI CS high before any LCD traffic (shared bus).
    gpio_init(PIN_LORA_CS);
    gpio_set_dir(PIN_LORA_CS, GPIO_OUT);
    gpio_put(PIN_LORA_CS, 1);

    // Backlight via PWM on GPIO25 (8-bit, ~19 kHz). GPIO25 only reaches the panel
    // once the IO expander routes GPIO25_RP_DIR to the RP2350 (ioexp_init), so call
    // that next. PWM lets us dim — full brightness clips a camera; games can dim too.
    gpio_set_function(PIN_LCD_BL, GPIO_FUNC_PWM);
    uint slice = pwm_gpio_to_slice_num(PIN_LCD_BL);
    pwm_set_wrap(slice, 255);
    pwm_set_clkdiv(slice, 50.0f);   // 250MHz/50/256 ~= 19.5 kHz
    pwm_set_enabled(slice, true);
    board_backlight_set(0);   // start dark; brightness set after display init
}

// level: 0 = off, 255 = full brightness (8-bit PWM duty).
void board_backlight_set(uint8_t level) {
    pwm_set_gpio_level(PIN_LCD_BL, (uint16_t)level);
}

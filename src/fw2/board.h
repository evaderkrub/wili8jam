// src/fw2/board.h — FreeWili 2 pin map + board bring-up.
//
// Target: FreeWili 2 display processor (RP2350B) + 480x320 ST7796 panel.
// Pin map source of truth: freewili-firmware/freewilimain/FW2Display_pin_definitions.h.
// There is NO LCD reset GPIO on this board (GPIO12 is DVI_CLK_N); the panel's RESX
// is gated by the PCAL6524 IO expander (SCREEN_NRST) and released in ioexp_init().
#ifndef FW2_BOARD_H
#define FW2_BOARD_H
#include <stdint.h>

// --- LCD (ST7796, 480x320, over SPI1) ---
#define PIN_LCD_DC     8    // LCD_DC_D: data/command (also CC1101 MISO — radio parked)
#define PIN_LCD_CS     9    // LCD_CS_D: chip select, active low
#define PIN_LCD_SCLK   10   // LCD_SCLK_D: SPI1 SCK
#define PIN_LCD_MOSI   11   // LCD_MOSI_D: SPI1 TX
#define PIN_LCD_TE     33   // LCD_TE: tearing-effect output from panel (unused for now)
#define PIN_LCD_BL     25   // BACKLIGHT_EN: plain on/off

// --- Bus hygiene ---
#define PIN_LORA_CS    23   // CC1101 SPI CS: park HIGH so the radio never drives shared lines

// --- Audio (NAU88C10 codec) ---
#define PIN_AUDIO_DATA 5    // SPK_DIN: I2S data into the codec (PIO out)
#define PIN_AUDIO_DIN  4    // SPK_DOUT: codec ADC data into the MCU (PIO in)
#define PIN_AUDIO_LRCK 6    // SPK_LRCK: I2S word clock
#define PIN_AUDIO_BCLK 7    // SPK_BCLK: I2S bit clock
#define PIN_AUDIO_MCLK 22   // SPK_MCLK: 256*fs square wave
#define PIN_I2C1_SDA   26   // I2C1_SDA: codec/ioexp/touch/sensors control bus
#define PIN_I2C1_SCL   27   // I2C1_SCL

// --- PDM microphones ---
#define PIN_MIC_CLK   28
#define PIN_MIC_SIG1  29
#define PIN_MIC_SIG2  30

// --- Misc peripherals (later phases) ---
#define PIN_HAPTIC    46   // haptic motor
#define PIN_WS2812    21   // 7 WS2812 LEDs (signal inverted by driver chip)
#define PIN_IR_TX     20
#define PIN_IR_RX     24
#define PIN_PSRAM_CS  47   // APS6404 QSPI chip select

// --- Clocks ---
// Overclock to 250 MHz @ vreg 1.25 V. Firmware runs from RAM (copy_to_ram) so
// flash XIP timing doesn't cap clk_sys. SPI is pinned independently (st7796.c).
#define BOARD_SYS_CLOCK_KHZ 250000

#ifdef __cplusplus
extern "C" {
#endif

// Bring up clocks (250 MHz + vreg 1.25 V + clk_peri re-source), park LoRa CS,
// backlight GPIO. Call ioexp_init() AFTER this to release the panel reset and
// route GPIO25 backlight control to the RP2350.
void board_init(void);

// Backlight: 0 = off, nonzero = on (plain GPIO; PWM dimming is a later phase).
void board_backlight_set(uint8_t level);

#ifdef __cplusplus
}
#endif

#endif // FW2_BOARD_H

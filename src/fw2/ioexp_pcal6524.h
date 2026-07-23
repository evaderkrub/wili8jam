// src/fw2/ioexp_pcal6524.h — FW2 display-side PCAL6524 IO expander (I2C1 @0x23).
// Gates hub power (HP1/HP2), MIC_PWR, the USB D+ pull-up, the shared LCD reset
// (SCREEN_NRST), and routes GPIO25 backlight control to the RP2350.
#ifndef IOEXP_PCAL6524_H
#define IOEXP_PCAL6524_H
#include <stdint.h>
#include <stdbool.h>

// 24 expander pins; enum index = bit position (byte = index/8, bit = index%8).
typedef enum {
    IOEXP_HP1_EN = 0, IOEXP_UART1_RTS_DIR, IOEXP_UART1_RX_DIR, IOEXP_UART1_TX_DIR,
    IOEXP_SPI1_TX_DIR, IOEXP_SPI1_RX_DIR, IOEXP_SPI1_CS_DIR, IOEXP_SPI1_SCLK_DIR,
    IOEXP_UART1_CTS_DIR, IOEXP_V2_1, IOEXP_SCREEN_NRST, IOEXP_V1_1,
    IOEXP_HP2_EN, IOEXP_GPIO25_RP_DIR, IOEXP_I2C_PULL, IOEXP_MIC_PWR,
    IOEXP_IR_PWR,
    IOEXP_USB_DPLUS_EN,   // P2_1: enables the 1.5K USB D+ pull-up
    IOEXP_MCLR, IOEXP_EXT_VREF,
    IOEXP_INT_VREF, IOEXP_P5V_VREF, IOEXP_P3V3_VREF, IOEXP_LED3,
    IOEXP_PIN_COUNT
} ioexp_pin_t;

// Pack 24 booleans LSB-first into 3 bytes (bit = pin%8, byte = pin/8). Pure.
static inline void ioexp_pack(const uint8_t flags[IOEXP_PIN_COUNT], uint8_t out[3]) {
    out[0] = out[1] = out[2] = 0;
    for (int i = 0; i < IOEXP_PIN_COUNT; i++)
        if (flags[i]) out[i / 8] |= (uint8_t)(1u << (i % 8));
}

// Safe defaults: enable I2C bus pulls, RELEASE the LCD reset (else the panel
// ignores SPI and stays dark), route GPIO25 backlight to the RP2350. USB D+
// starts disconnected. All outputs except MCLR (hardware input). Pure.
static inline void ioexp_defaults(uint8_t values[IOEXP_PIN_COUNT],
                                  uint8_t dir_input[IOEXP_PIN_COUNT]) {
    for (int i = 0; i < IOEXP_PIN_COUNT; i++) { values[i] = 0; dir_input[i] = 0; }
    values[IOEXP_I2C_PULL] = 1;
    values[IOEXP_SCREEN_NRST] = 1;
    values[IOEXP_GPIO25_RP_DIR] = 1;
    values[IOEXP_USB_DPLUS_EN] = 0;
    dir_input[IOEXP_MCLR] = 1;
}

// ---- Hardware driver ----
bool ioexp_init(void);                  // I2C1 up + write defaults (outputs then dirs)
void ioexp_usb_dplus_drive(bool level); // gate the 1.5K USB D+ pull-up + commit
void ioexp_mic_pwr_drive(bool on);      // drive MIC_PWR (active-high) + commit
void ioexp_hub_power(bool on);          // drive HP1_EN + HP2_EN (USB hub port power) + commit
void ioexp_screen_reset_pulse(void);    // hardware-reset the LCD: NRST low -> high + 120 ms settle
bool ioexp_commit(void);                // rewrite the 3 output ports from the shadow

#endif // IOEXP_PCAL6524_H

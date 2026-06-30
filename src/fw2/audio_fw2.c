// src/fw2/audio_fw2.c — FreeWili 2 audio output (NAU88C10 + I2S, streaming).
//
// Implements the engine's audio.h seam. The PICO-8 SFX/music engine (p8_sfx.c)
// generates samples at 22050 Hz; this backend pulls them once per output sample
// via a ping-pong DMA double-buffer refilled in a DMA IRQ, feeding the I2S PIO
// that clocks the NAU88C10 codec (mono speaker out). Mirrors the Fruit Jam
// streaming pattern but on FreeWili 2's pins/codec.
#include "audio.h"
#include "codec_nau88c10.h"
#include "board.h"
#include "diag.h"
#include "p8_sfx.h"
#include "lua.h"
#include "lauxlib.h"
#include "pico/stdlib.h"
#include "hardware/pio.h"
#include "hardware/pwm.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "i2s_duplex.pio.h"

#define SAMPLE_RATE     22050u            // matches p8_sfx.c (correct pitch); codec SMPLR
                                          // set to 24 kHz (nearest standard) in codec init
#define BUFFER_FRAMES   256
#define AUD_PIO         pio0
#define AUD_SM          0

static int32_t  audio_buf[2][BUFFER_FRAMES];   // each uint32 = [L16|R16]
static int      dma_tx_a, dma_tx_b, dma_rx;
static volatile uint32_t rx_sink;
static volatile bool audio_paused = false;

// Fill one buffer from the PICO-8 mixer (mono, duplicated L/R).
static void __not_in_flash_func(fill_buf)(int32_t *buf) {
    if (audio_paused) { for (int i = 0; i < BUFFER_FRAMES; i++) buf[i] = 0; return; }
    for (int i = 0; i < BUFFER_FRAMES; i++) {
        int32_t mix = p8_sfx_mix_sample();
        if (mix > 32767) mix = 32767;
        if (mix < -32768) mix = -32768;
        int16_t s = (int16_t)mix;
        buf[i] = ((int32_t)s << 16) | (uint16_t)s;   // L in high half, R in low half
    }
}

static void __not_in_flash_func(audio_dma_irq)(void) {
    if (dma_irqn_get_channel_status(1, dma_tx_a)) {
        dma_irqn_acknowledge_channel(1, dma_tx_a);
        fill_buf(audio_buf[0]);
        dma_channel_set_read_addr(dma_tx_a, audio_buf[0], false);
        dma_channel_set_trans_count(dma_tx_a, BUFFER_FRAMES, false);
    }
    if (dma_irqn_get_channel_status(1, dma_tx_b)) {
        dma_irqn_acknowledge_channel(1, dma_tx_b);
        fill_buf(audio_buf[1]);
        dma_channel_set_read_addr(dma_tx_b, audio_buf[1], false);
        dma_channel_set_trans_count(dma_tx_b, BUFFER_FRAMES, false);
    }
}

static void i2s_setup(uint32_t fs) {
    // MCLK = 256*fs square wave on GPIO22 (codec MCLK-direct, no PLL).
    gpio_set_function(PIN_AUDIO_MCLK, GPIO_FUNC_PWM);
    uint slice = pwm_gpio_to_slice_num(PIN_AUDIO_MCLK);
    uint32_t ticks = clock_get_hz(clk_sys) / (256u * fs);
    pwm_set_wrap(slice, ticks - 1);
    pwm_set_gpio_level(PIN_AUDIO_MCLK, ticks / 2);
    pwm_set_enabled(slice, true);

    uint offset = pio_add_program(AUD_PIO, &i2s_duplex_program);
    pio_sm_config c = i2s_duplex_program_get_default_config(offset);
    sm_config_set_out_pins(&c, PIN_AUDIO_DATA, 1);       // GPIO5 DAC out
    sm_config_set_in_pins(&c, PIN_AUDIO_DIN);            // GPIO4 ADC in (drained)
    sm_config_set_sideset_pins(&c, PIN_AUDIO_LRCK);      // bit0 LRCK(6), bit1 BCLK(7)
    sm_config_set_out_shift(&c, false, true, 32);        // MSB first, autopull 32
    sm_config_set_in_shift(&c, false, true, 32);         // MSB first, autopush 32
    pio_gpio_init(AUD_PIO, PIN_AUDIO_DATA);
    pio_gpio_init(AUD_PIO, PIN_AUDIO_LRCK);
    pio_gpio_init(AUD_PIO, PIN_AUDIO_BCLK);
    gpio_set_function(PIN_AUDIO_DIN, GPIO_FUNC_PIO0);
    pio_sm_init(AUD_PIO, AUD_SM, offset, &c);
    uint out_mask = (1u << PIN_AUDIO_DATA) | (3u << PIN_AUDIO_LRCK);
    pio_sm_set_pindirs_with_mask(AUD_PIO, AUD_SM, out_mask, out_mask | (1u << PIN_AUDIO_DIN));
    pio_sm_set_clkdiv(AUD_PIO, AUD_SM, (float)clock_get_hz(clk_sys) / (96.0f * (float)fs));
    pio_sm_set_enabled(AUD_PIO, AUD_SM, true);   // run now (TX FIFO empty = silence)
}

bool audio_init(void) {
    // Order mirrors the proven reference: codec init (no MCLK needed) -> unmute ->
    // route to speaker -> start I2S clocks -> arm DMA.
    codec_nau88c10_init();
    codec_nau88c10_dac_mute(false);
    codec_nau88c10_set_output(CODEC_OUT_SPEAKER);
    i2s_setup(SAMPLE_RATE);

    dma_tx_a = dma_claim_unused_channel(true);
    dma_tx_b = dma_claim_unused_channel(true);
    dma_rx   = dma_claim_unused_channel(true);
    for (int i = 0; i < 2; i++) for (int j = 0; j < BUFFER_FRAMES; j++) audio_buf[i][j] = 0;

    uint tx_dreq = pio_get_dreq(AUD_PIO, AUD_SM, true);
    int  chans[2] = { dma_tx_a, dma_tx_b };
    for (int i = 0; i < 2; i++) {
        dma_channel_config cfg = dma_channel_get_default_config(chans[i]);
        channel_config_set_transfer_data_size(&cfg, DMA_SIZE_32);
        channel_config_set_read_increment(&cfg, true);
        channel_config_set_write_increment(&cfg, false);
        channel_config_set_dreq(&cfg, tx_dreq);
        channel_config_set_chain_to(&cfg, chans[i ^ 1]);
        dma_channel_configure(chans[i], &cfg, &AUD_PIO->txf[AUD_SM],
                              audio_buf[i], BUFFER_FRAMES, false);
    }
    dma_irqn_set_channel_enabled(1, dma_tx_a, true);
    dma_irqn_set_channel_enabled(1, dma_tx_b, true);
    irq_set_exclusive_handler(DMA_IRQ_1, audio_dma_irq);
    irq_set_enabled(DMA_IRQ_1, true);

    // RX drain: the duplex PIO autopushes; if RX is never read the SM stalls and
    // TX stops. One free-running DMA discards RX for ~54 h at 22 kHz.
    dma_channel_config rc = dma_channel_get_default_config(dma_rx);
    channel_config_set_transfer_data_size(&rc, DMA_SIZE_32);
    channel_config_set_read_increment(&rc, false);
    channel_config_set_write_increment(&rc, false);
    channel_config_set_dreq(&rc, pio_get_dreq(AUD_PIO, AUD_SM, false));
    dma_channel_configure(dma_rx, &rc, (void *)&rx_sink, &AUD_PIO->rxf[AUD_SM],
                          0xFFFFFFFFu, true);

    dma_channel_start(dma_tx_a);
    DIAG("audio: NAU88C10 + I2S @ %u Hz up (DAC unmuted, speaker)\n", SAMPLE_RATE);
    return true;
}

void audio_pause(void)  { audio_paused = true; }
void audio_resume(void) { audio_paused = false; }
void audio_tone(int channel, float freq, int duration_ms, int waveform) {
    (void)channel; (void)freq; (void)duration_ms; (void)waveform;
}
void audio_stop(int channel) { (void)channel; }
void audio_volume(int level) { (void)level; }

static const luaL_Reg audiolib[] = { { NULL, NULL } };
int luaopen_audio(lua_State *L) { luaL_newlib(L, audiolib); return 1; }

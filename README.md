# wili8jam

A PICO-8-compatible fantasy console for the RP2350B, targeting two boards: the [Adafruit Fruit Jam](https://www.adafruit.com/product/6313) and the [FreeWili 2](https://freewili.com).

Runs PICO-8 `.p8` and `.p8.png` cartridges with the full game loop, graphics, audio, and input. On the **Fruit Jam** it drives DVI video, I2S audio, and USB keyboard/mouse/gamepad with an interactive Lua REPL and on-device code editor. On the **FreeWili 2** it drives the ST7796 LCD, NAU88C10 audio, and FT6336U capacitive touch, loading carts from a USB thumb drive or baked-in ROM.

## Features

- **PICO-8 cartridge runner** -- loads `.p8` and `.p8.png` files with full game loop (`_init`/`_update`/`_draw`)
- **100+ PICO-8 API functions** -- graphics, audio, input, math, strings, tables, memory, coroutines, cartdata
- **8-channel audio** -- 4-channel SFX engine (8 waveforms, 7 effects) + music pattern sequencer + 4-channel basic synth
- **PICO-8 syntax preprocessor** -- `!=`, `+=`, short-form `if`/`while`, `?print`, `//` comments, P8SCII glyphs, `0b` literals
- **128x128 DVI display** -- 4-bit indexed framebuffer with PICO-8 16-color palette, 3x scaled to 384x384
- **Interactive Lua 5.4 REPL** -- serial terminal over USB CDC and on-screen console
- **On-device code editor** -- syntax highlighting, copy/paste, load/save `.p8` files
- **Cart picker UI** -- browse and launch cartridges from the SD card
- **USB input** -- keyboard, mouse, and gamepad via PIO-USB host (simultaneous with USB serial)
- **8 MB PSRAM heap** -- Lua allocations backed by TLSF allocator on external PSRAM

## Targets

The PICO-8 engine is shared; each board has its own backend, selected at build time with `-DWILI8_TARGET` (default `fruitjam`).

| | Fruit Jam (default) | FreeWili 2 |
|-|-|-|
| **SoC** | RP2350B | RP2350B |
| **Display** | DVI 640x480 via HSTX, 128x128 @ 3x | ST7796 480x320 SPI, 128x128 @ 2x centered |
| **Audio** | TLV320DAC3100 (I2S) | NAU88C10 (I2S) |
| **Input** | USB keyboard / mouse / gamepad | FT6336U touch: on-screen d-pad + O/X, game-area touch -> mouse |
| **Storage** | microSD (FAT32) | USB-MSC thumb drive (host mode) + baked-in ROM carts |
| **UI** | REPL + on-device editor + cart picker | Touch cart picker + read-only code viewer |
| **Flash** | UF2 over BOOTSEL | SWD via OpenOCD (debug probe) |
| **Build target** | `wili8jam` | `wili8jam_freewili2` |

Both targets share the 8 MB PSRAM Lua heap and the full PICO-8 API + preprocessor.

## Hardware

| | |
|-|-|
| **Board** | Adafruit Fruit Jam (RP2350B) |
| **CPU** | Dual ARM Cortex-M33 @ 252 MHz |
| **RAM** | 520 KB SRAM + 8 MB PSRAM |
| **Storage** | microSD (FAT32) |
| **Display** | DVI via HSTX (640x480@60Hz) |
| **Audio** | I2S to TLV320DAC3100 DAC |
| **Input** | USB-A host port (keyboard, mouse, gamepad) |
| **Serial** | USB-C (CDC terminal) |

## Building

### Prerequisites

- [Pico SDK 2.2.0](https://github.com/raspberrypi/pico-sdk) (required for Fruit Jam board definition)
- ARM GCC toolchain (14.2.1 or later)
- CMake 3.30+
- Make (or another CMake-supported generator)

### Build

```bash
cd build
cmake .. -G "Unix Makefiles"
make -j8
```

Output: `build/wili8jam.uf2` (~950 KB)

### Flash

Hold BOOTSEL on the Fruit Jam while connecting USB-C, then copy `wili8jam.uf2` to the mounted drive.

### FreeWili 2

The FreeWili 2 backend builds the `wili8jam_freewili2` target and is flashed over SWD with a debug probe (no UF2/BOOTSEL). PowerShell helper scripts in `tools/fw2/` wrap the toolchain:

```powershell
tools/fw2/build.ps1     # configure + build (Ninja, -DWILI8_TARGET=freewili2)
tools/fw2/flash.ps1     # program + verify + reset over OpenOCD (cmsis-dap)
tools/fw2/rtt.ps1       # capture the SEGGER RTT log over the debug probe
```

Or configure manually:

```bash
cmake -B build-fw2 -G Ninja -DWILI8_TARGET=freewili2 -DPICO_PLATFORM=rp2350
cmake --build build-fw2 --target wili8jam_freewili2
```

Carts load from a USB thumb drive (`/carts` or root); a set of license-clean carts is baked into the firmware as an always-present fallback.

### Tests

The PICO-8 preprocessor has a host-side test suite that runs natively:

```bash
gcc -o test_preprocess src/test_p8_preprocess.c src/p8_preprocess.c tlsf/tlsf.c -Isrc -Itlsf -lm -DTEST_HOST
./test_preprocess
```

## Usage

### Serial REPL

Connect to the USB-C serial port (115200 baud). You get a Lua 5.4 REPL with PICO-8 API functions available as globals.

```
> print("hello")
hello
> circfill(64,64,20,8)
> flip()
```

Built-in commands: `ls`, `cd`, `load`, `run`, `edit`, `save`, `cls`, `help`, `info`, `reboot`

### Running Cartridges

Place `.p8` or `.p8.png` files on the SD card root.

- **Auto-run:** Name a file `main.p8` to run it on boot
- **REPL:** Type `load game` then `run`, or `load("game.p8")`
- **Cart picker:** Boot without `main.p8` on the SD to get a file browser

Press **ESC** to exit a running cartridge back to the REPL. Type `resume` to re-enter without resetting.

### Code Editor

Press **ESC** from the REPL to enter the editor. Press **ESC** again to return to the REPL. Editor state persists between switches.

- Arrow keys, Home/End, PgUp/PgDn for navigation
- Shift+arrows for selection, Ctrl+C/X/V for clipboard, Ctrl+A to select all
- Syntax highlighting for Lua keywords, strings, numbers, comments
- Save from the REPL with `save filename` (`.p8` extension added automatically)
- If a cart is loaded, `edit` opens its code automatically

## Source Files

| File | Purpose |
|------|---------|
| `src/main.cpp` | Fruit Jam entry point, init sequence, REPL loop, Lua library registration |
| `src/main_freewili2.cpp` | FreeWili 2 entry point: board bring-up, touch-driven cart picker loop |
| `src/fw2/` | FreeWili 2 backend: ST7796 display, NAU88C10 audio, FT6336U touch, USB-MSC host, PSRAM, baked ROM carts |
| `src/dvi.c/h` | HSTX DVI driver: 640x480@60Hz timing, DMA command list, TMDS encoding |
| `src/gfx.c/h` | 128x128 4-bit indexed framebuffer, drawing primitives, font rendering |
| `src/audio.c/h` | I2S codec init (I2C), PIO program, DMA ISR, 4-channel basic synth |
| `src/audio_i2s.pio` | PIO I2S transmitter program |
| `src/input.c/h` | HID keyboard state, PICO-8 button mapping, gamepad parsing, mouse |
| `src/sdcard.c/h` | SD card SPI driver |
| `src/psram.h` | PSRAM initialization via QMI hardware registers |
| `src/p8_api.c/h` | Full PICO-8 API: 100+ Lua globals |
| `src/p8_cart.c/h` | .p8 file parser, game loop runner, cart picker UI |
| `src/p8_png.c/h` | .p8.png loader: PNG decoder, DEFLATE decompressor, steganography, PXA |
| `src/p8_preprocess.c/h` | PICO-8 syntax preprocessor |
| `src/p8_sfx.c/h` | SFX engine + music pattern sequencer |
| `src/p8_console.c/h` | On-screen text console |
| `src/p8_editor.c/h` | On-device code editor |
| `src/test_p8_preprocess.c` | 54 host-side preprocessor tests |

### Vendored Libraries

| Directory | Source |
|-----------|--------|
| `lua-5.4.7/src/` | [Lua 5.4.7](https://www.lua.org/) (LUA_32BITS=1, patched luaconf.h) |
| `tlsf/` | [TLSF v3.1](http://www.gii.upv.es/tlsf/) allocator for PSRAM |
| `fatfs/` | [FatFS R0.15](http://elm-chan.org/fsw/ff/) + custom diskio with PSRAM bounce buffer |
| `Pico-PIO-USB/` | [Pico-PIO-USB](https://github.com/sekigon-gonnern/Pico-PIO-USB) |
| `usb-host/` | TinyUSB host wrappers (HID keyboard/mouse/gamepad, CDC, MSC) |

## Acknowledgments

- [Lua](https://www.lua.org/) by PUC-Rio
- [PICO-8](https://www.lexaloffle.com/pico-8.php) by Lexaloffle Games
- [yocto-8](https://github.com/yocto-8/yocto-8) -- P8SCII font data (MIT license)
- [Raspberry Pi Pico SDK](https://github.com/raspberrypi/pico-sdk)

PICO-8 is a trademark of Lexaloffle Games. This project is not affiliated with or endorsed by Lexaloffle.

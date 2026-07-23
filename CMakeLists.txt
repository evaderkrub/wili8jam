cmake_minimum_required(VERSION 3.30)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(PICO_PLATFORM rp2350)

# --- Target board selection ---------------------------------------------------
# WILI8_TARGET picks which board backend builds. Must be resolved BEFORE the SDK
# is initialized, because PICO_BOARD is baked in at pico_sdk_init() time.
#   fruitjam  (default) -> existing Adafruit Fruit Jam firmware (target: wili8jam)
#   freewili2           -> FreeWili 2 firmware (target: wili8jam_freewili2)
set(WILI8_TARGET fruitjam CACHE STRING "Board target: fruitjam | freewili2")
if(WILI8_TARGET STREQUAL "freewili2")
    # Custom board header in src/boards/freewili2.h. Do NOT also pass -DPICO_BOARD.
    set(PICO_BOARD freewili2 CACHE STRING "Board type")
    list(APPEND PICO_BOARD_HEADER_DIRS "${CMAKE_CURRENT_LIST_DIR}/src/boards")
else()
    set(PICO_BOARD adafruit_fruit_jam CACHE STRING "Board type")
endif()

if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.2.0)
set(toolchainVersion 14_2_Rel1)
set(picotoolVersion 2.2.0)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()

# Pico-PIO-USB path must be set BEFORE pico_sdk_init() so TinyUSB creates the target
set(PICO_PIO_USB_PATH ${CMAKE_CURRENT_SOURCE_DIR}/Pico-PIO-USB)

include(pico_sdk_import.cmake)

project(wili8jam C CXX ASM)

pico_sdk_init()

# --- Lua 5.4.7 static library ---
set(LUA_SRC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lua-5.4.7/src)

file(GLOB LUA_CORE_SOURCES ${LUA_SRC_DIR}/*.c)
# Remove standalone program mains
list(REMOVE_ITEM LUA_CORE_SOURCES
    ${LUA_SRC_DIR}/lua.c
    ${LUA_SRC_DIR}/luac.c
)

add_library(lua54 STATIC ${LUA_CORE_SOURCES})

target_include_directories(lua54 PUBLIC ${LUA_SRC_DIR})

# luaconf overrides for embedded use (luaconf.h has #ifndef guards for these)
target_compile_definitions(lua54 PUBLIC
    LUA_32BITS=1
    LUAI_MAXSTACK=2000
)
target_compile_definitions(lua54 PRIVATE
    LUA_USE_C89
)

# Ensure Lua is built as C
set_target_properties(lua54 PROPERTIES LINKER_LANGUAGE C)

# --- TLSF allocator (vendored) ---
add_library(tlsf STATIC tlsf/tlsf.c)
target_include_directories(tlsf PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# --- FatFS library (SD card) ---
add_library(fatfs STATIC
    fatfs/ff.c
    fatfs/ffunicode.c
    fatfs/ffsystem.c
    fatfs/diskio.c
)
target_include_directories(fatfs PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/fatfs
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)

if(WILI8_TARGET STREQUAL "fruitjam")
# ============================ Fruit Jam target ================================
# --- USB Host library (PIO-USB, HID, XInput, CDC, MSC) ---
set(FWUSBHOST_TUSB_DEBUG_LEVEL 2)  # output goes to ring buffer, dumped via 'info'
add_subdirectory(usb-host)

# --- Main executable ---
add_executable(wili8jam
    src/main.cpp
    src/sdcard.c
    src/dvi.c
    src/gfx.c
    src/input.c
    src/audio.c
    src/p8_preprocess.c
    src/p8_api.c
    src/p8_sfx.c
    src/p8_cart.c
    src/p8_png.c
    src/p8_console.c
    src/p8_editor.c
    # TinyUSB host stack — must be compiled in the executable (not fwUSBHost lib)
    # to avoid duplicate symbols with the device stack from pico_stdio_usb
    ${FWUSBHOST_TINYUSB_HOST_SOURCES}
)

# Generate PIO header for I2S audio
pico_generate_pio_header(wili8jam ${CMAKE_CURRENT_SOURCE_DIR}/src/audio_i2s.pio)

# usb-host/ and tusb_xinput/ include dirs come from fwUSBHost target
target_include_directories(wili8jam PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${LUA_SRC_DIR}
)

target_link_libraries(wili8jam PRIVATE
    lua54
    tlsf
    fatfs
    fwUSBHost
    pico_stdlib
    hardware_pio
    hardware_spi
    hardware_sync
    hardware_dma
    hardware_clocks
    hardware_i2c
)

# Increase stack size — default 0x800 (2KB) is too small for Lua + FatFS
# Lua call chain can be deep; FIL structs now static to save stack space
target_compile_definitions(wili8jam PRIVATE PICO_STACK_SIZE=0x1000)

# SDK's stdio_usb handles CDC serial (device descriptors, tud_task timer, etc.)
pico_enable_stdio_usb(wili8jam 1)
pico_enable_stdio_uart(wili8jam 0)

pico_add_extra_outputs(wili8jam)

elseif(WILI8_TARGET STREQUAL "freewili2")
# ============================ FreeWili 2 target ===============================
# Skeleton (Phase 1): platform bring-up + RTT only. Engine/display/audio/USB
# sources are added in later phases.
add_executable(wili8jam_freewili2
    src/main_freewili2.cpp
    # --- FreeWili 2 board backend ---
    src/fw2/board.c
    src/fw2/ioexp_pcal6524.c
    src/fw2/st7796.c
    src/fw2/font5x7.c
    src/fw2/display_fw2.c
    src/fw2/psram_fw2.c
    src/fw2/audio_fw2.c
    src/fw2/codec_nau88c10.c
    src/fw2/diskio_fw2.c
    src/fw2/host_stubs.c
    src/fw2/carts_rom.c
    src/fw2/ft6336.c
    src/fw2/uartkbd.c
    src/fw2/uartkbd_parse.c
    src/fw2/hw_buttons.c
    src/fw2/panel_status.c
    src/fw2/touch_input.c
    src/fw2/picker.c
    src/fw2/codeview.c
    # --- Native USB-MSC host stack (no TinyUSB) ---
    src/fw2/usb/usb_core.c
    src/fw2/usb/usb_hcd.c
    src/fw2/usb/usb_hub.c
    src/fw2/usb/usb_msc.c
    src/fw2/usb/usb_parse.c
    # --- Portable PICO-8 engine (shared with the Fruit Jam target) ---
    src/gfx.c
    src/input.c
    src/p8_api.c
    src/p8_cart.c
    src/p8_console.c
    src/p8_console_scroll.c
    src/p8_editor.c
    src/p8_editor_shell.c
    src/p8_editor_gfx.c
    src/p8_editor_sfx.c
    src/p8_editor_music.c
    src/p8_editor_map.c
    src/p8_png.c
    src/p8_preprocess.c
    src/p8_rom.c
    src/p8_sheet_ops.c
    src/p8_sfx.c
    src/p8_sfx_ops.c
    src/p8_map_ops.c
    # --- FatFS (ff.c + our ramdisk/USB diskio, NOT the SD diskio) ---
    fatfs/ff.c
    fatfs/ffunicode.c
    fatfs/ffsystem.c
    # --- Diagnostics ---
    third_party/segger_rtt/SEGGER_RTT.c
    third_party/segger_rtt/SEGGER_RTT_printf.c
)

target_include_directories(wili8jam_freewili2 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/fw2
    ${CMAKE_CURRENT_SOURCE_DIR}/src/fw2/usb
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/fatfs
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/segger_rtt
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${LUA_SRC_DIR}
)

target_link_libraries(wili8jam_freewili2 PRIVATE
    lua54
    tlsf
    pico_stdlib
    hardware_clocks
    hardware_pll
    hardware_gpio
    hardware_resets
    hardware_spi
    hardware_dma
    hardware_irq
    hardware_pwm
    hardware_i2c
    hardware_pio
    hardware_uart
)

pico_generate_pio_header(wili8jam_freewili2 ${CMAKE_CURRENT_SOURCE_DIR}/src/fw2/i2s_duplex.pio)

target_compile_definitions(wili8jam_freewili2 PRIVATE PICO_STACK_SIZE=0x1000)

# copy_to_ram keeps the whole image in the 520 KB SRAM, so optimize the FreeWili 2
# target for SIZE (-Os) rather than speed — frees RAM headroom for the engine +
# Lua + FatFS + USB stack. Overrides the Release -O3 (last -O flag wins).
target_compile_options(wili8jam_freewili2 PRIVATE -Os)

# USB is host-mode; no CDC/UART stdio. Diagnostics go over SEGGER RTT.
pico_enable_stdio_usb(wili8jam_freewili2 0)
pico_enable_stdio_uart(wili8jam_freewili2 0)

# Run from RAM (flash XIP timing doesn't cap clk_sys; matches reference clocks).
pico_set_binary_type(wili8jam_freewili2 copy_to_ram)

pico_add_extra_outputs(wili8jam_freewili2)
endif()

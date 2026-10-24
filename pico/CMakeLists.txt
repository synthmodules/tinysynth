# tinysynth on a Pico board. The same sources build for the RP2040 and the
# RP2350; the board selects the platform and the clock.

cmake_minimum_required(VERSION 3.13)

if(NOT DEFINED ENV{PICO_SDK_PATH})
    message(FATAL_ERROR "PICO_SDK_PATH is not set")
endif()

if(NOT DEFINED PICO_BOARD)
    set(PICO_BOARD waveshare_rp2350_pizero CACHE STRING "")
endif()

include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)

if(NOT DEFINED ENV{PICO_EXTRAS_PATH})
    message(FATAL_ERROR "PICO_EXTRAS_PATH is not set (pico_audio_i2s)")
endif()
include($ENV{PICO_EXTRAS_PATH}/external/pico_extras_import.cmake)

project(tspico C CXX)

add_compile_definitions(PICO_AUDIO_RP2350_OVERLAY_SDK_SPINLOCKS=1)
pico_sdk_init()

if(NOT DEFINED ENV{PICO_PIO_USB_PATH})
    message(FATAL_ERROR "PICO_PIO_USB_PATH is not set")
endif()
add_subdirectory($ENV{PICO_PIO_USB_PATH}
                 ${CMAKE_CURRENT_BINARY_DIR}/pico_pio_usb)

if(NOT PICO_TINYUSB_PATH)
    set(PICO_TINYUSB_PATH ${PICO_SDK_PATH}/lib/tinyusb)
endif()

find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(TS_MODULE_FILE
    "${CMAKE_CURRENT_SOURCE_DIR}/../build/tiny/pico/tiny-pico.synthmodule"
    CACHE FILEPATH "the -pico.synthmodule to load")
if(NOT EXISTS "${TS_MODULE_FILE}")
    message(FATAL_ERROR
        "no module at ${TS_MODULE_FILE}; run 'make pico MODULE=<name>' first")
endif()
set(TS_MODULE_C ${CMAKE_CURRENT_BINARY_DIR}/module_image.c)
add_custom_command(
    OUTPUT ${TS_MODULE_C}
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/embed_module.py
        ${TS_MODULE_FILE} ${TS_MODULE_C}
    DEPENDS ${TS_MODULE_FILE}
        ${CMAKE_CURRENT_SOURCE_DIR}/embed_module.py
    COMMENT "Embedding ${TS_MODULE_FILE}"
    VERBATIM
)

add_executable(tspico
    main.c
    pcm5122.c
    usb_descriptors.c
    usb_midi.c
    usb_host.c
    ts_elf_pico.c
    ${TS_MODULE_C}
    ${PICO_TINYUSB_PATH}/src/portable/raspberrypi/pio_usb/dcd_pio_usb.c
    ${PICO_TINYUSB_PATH}/src/portable/raspberrypi/pio_usb/hcd_pio_usb.c
)

target_include_directories(tspico PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
    ${PICO_EXTRAS_PATH}/src/common/pico_audio/include
    ${PICO_EXTRAS_PATH}/src/common/pico_util_buffer/include
    ${PICO_EXTRAS_PATH}/src/rp2_common/pico_audio_i2s/include
)

target_compile_options(tspico PRIVATE -Wall -Wextra)

if(PICO_BOARD STREQUAL "waveshare_rp2040_pizero")
    set(TS_PIO_USB_DP_PIN 6)
else()
    set(TS_PIO_USB_DP_PIN 28)
endif()

target_compile_definitions(tspico PRIVATE
    PICO_STACK_SIZE=0x1000
    PICO_CORE1_STACK_SIZE=0x1000
    PICO_AUDIO_I2S_DATA_PIN=21
    PICO_AUDIO_I2S_CLOCK_PIN_BASE=18
    PIO_USB_USE_TINYUSB
    PIO_USB_DP_PIN_DEFAULT=${TS_PIO_USB_DP_PIN}
)

target_link_libraries(tspico PRIVATE
    pico_stdlib
    pico_audio_i2s
    hardware_i2c
    tinyusb_device
    tinyusb_host
    pico_pio_usb
    pico_multicore
    pico_bootsel_via_double_reset
)

pico_enable_stdio_uart(tspico 1)
pico_enable_stdio_usb(tspico 0)
pico_add_extra_outputs(tspico)

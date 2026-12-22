# SPDX-License-Identifier: GPL-3.0-only
cmake_minimum_required(VERSION 3.13)

set(PICO_BOARD waveshare_rp2350_plus_16mb CACHE STRING "Pico board" FORCE)
set(PICO_PLATFORM rp2350-arm-s CACHE STRING "RP2350 ARM Cortex-M33 platform" FORCE)
set(PICO_COMPILER pico_arm_cortex_m33_gcc CACHE STRING "Pico SDK ARM Cortex-M33 GCC toolchain" FORCE)
set(PICO_TINYUSB_PATH "${CMAKE_CURRENT_LIST_DIR}/third_party/tinyusb" CACHE PATH "Pinned TinyUSB source" FORCE)

include(pico_sdk_import.cmake)

project(pico_dac_stage3a C CXX ASM)

find_package(Git QUIET)
set(FW_GIT_SHA "unknown")
if (GIT_FOUND)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD
        WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/.."
        RESULT_VARIABLE FW_GIT_REV_RESULT
        OUTPUT_VARIABLE FW_GIT_REV
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" status --porcelain --untracked-files=no
        WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/.."
        RESULT_VARIABLE FW_GIT_STATUS_RESULT
        OUTPUT_VARIABLE FW_GIT_STATUS
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
    if (FW_GIT_REV_RESULT EQUAL 0 AND FW_GIT_STATUS_RESULT EQUAL 0 AND FW_GIT_REV)
        set(FW_GIT_SHA "${FW_GIT_REV}")
        if (FW_GIT_STATUS)
            string(APPEND FW_GIT_SHA "-dirty")
        endif ()
    endif ()
endif ()

if (NOT PICO_SDK_VERSION_STRING STREQUAL "2.3.1")
    message(FATAL_ERROR "Pico SDK 2.3.1 is required; found ${PICO_SDK_VERSION_STRING}")
endif ()

if (NOT PICO_PLATFORM STREQUAL "rp2350-arm-s")
    message(FATAL_ERROR "RP2350 ARM Cortex-M33 platform is required; found ${PICO_PLATFORM}")
endif ()

if (NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "cortex-m33")
    message(FATAL_ERROR "Cortex-M33 toolchain is required; found ${CMAKE_SYSTEM_PROCESSOR}")
endif ()

add_compile_definitions(
    PICO_DEFAULT_UART=0
    PICO_DEFAULT_UART_TX_PIN=0
    PICO_DEFAULT_UART_RX_PIN=1
    PICO_DEFAULT_UART_BAUD_RATE=115200
)

pico_sdk_init()

add_executable(pico_dac_stage3a
    src/audio_ring.c
    src/buttons.c
    src/i2s_audio.c
    src/i2s_tone.c
    src/main.c
    src/i2s_tone_samples.c
    src/oled.c
    src/oled_ui.c
    src/peq.c
    src/presets.c
    src/preset_flash.c
    src/limiter.c
    src/system_monitor.c
    src/usb_descriptors.c
    src/usb_device.c
)

target_compile_definitions(pico_dac_stage3a PRIVATE FW_GIT_SHA=\"${FW_GIT_SHA}\")

target_link_libraries(pico_dac_stage3a
    hardware_flash
    hardware_dma
    hardware_adc
    hardware_i2c
    hardware_irq
    pico_multicore
    hardware_pio
    hardware_pwm
    pico_stdlib
    hardware_clocks
    m
    tinyusb_device
)

target_include_directories(pico_dac_stage3a PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/src
)
pico_generate_pio_header(pico_dac_stage3a ${CMAKE_CURRENT_LIST_DIR}/src/i2s_tone.pio)

option(DAC_UART_DEBUG "Mirror diagnostics on UART0 TX (GP0) at 115200 baud" OFF)
if (DAC_UART_DEBUG)
    target_compile_definitions(pico_dac_stage3a PRIVATE DAC_UART_DEBUG=1)
    target_link_libraries(pico_dac_stage3a hardware_uart)
    set_target_properties(pico_dac_stage3a PROPERTIES OUTPUT_NAME pico_hpdp_uart_debug)
    set(DAC_VARIANT "UART Debug")
else()
    set(DAC_VARIANT "Standard")
endif ()

pico_enable_stdio_uart(pico_dac_stage3a 0)
pico_enable_stdio_usb(pico_dac_stage3a 0)
pico_set_binary_type(pico_dac_stage3a copy_to_ram)
pico_set_program_name(pico_dac_stage3a "Pico HPDP DAC")
# Keep the RP2350-E10 workaround block one sector below the 64 KiB preset ring.
if (PICO_RP2350_A2_SUPPORTED)
    set_property(TARGET pico_dac_stage3a PROPERTY PICOTOOL_EXTRA_UF2_ARGS "--abs-block;0x10feff00")
endif()
pico_add_extra_outputs(pico_dac_stage3a)

# Keep the two flashable images together, outside the build internals.
if (NOT PICO_NO_UF2 AND NOT PICO_NO_PICOTOOL)
    set(DAC_IMAGES "${CMAKE_CURRENT_LIST_DIR}/../tools/Firmware")
    add_custom_target(dac_images ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${DAC_IMAGES}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE_DIR:pico_dac_stage3a>/$<TARGET_FILE_BASE_NAME:pico_dac_stage3a>.uf2"
            "${DAC_IMAGES}/Pico HPDP DAC - ${DAC_VARIANT}.uf2"
        DEPENDS pico_dac_stage3a
        VERBATIM)
endif()

message(STATUS "Pico SDK version: ${PICO_SDK_VERSION_STRING}")
message(STATUS "Pico board: ${PICO_BOARD}")
message(STATUS "Pico platform: ${PICO_PLATFORM}")
message(STATUS "Pico toolchain file: ${CMAKE_TOOLCHAIN_FILE}")
message(STATUS "Pico target processor: ${CMAKE_SYSTEM_PROCESSOR}")

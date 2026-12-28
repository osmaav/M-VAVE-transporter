cmake_minimum_required(VERSION 3.13)
include(${CMAKE_CURRENT_LIST_DIR}/../pico_sdk_import.cmake)

project(rp2040_midi_hub C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

pico_sdk_init()

if(NOT DEFINED PIO_USB_PATH)
    set(PIO_USB_PATH "$ENV{HOME}/Pico-PIO-USB")
endif()

# ВАЖНО: задаём глобально ДО add_subdirectory, чтобы Pico-PIO-USB скомпилировал hcd_pio_usb.c
add_compile_definitions(PIO_USB_USE_TINYUSB)

add_subdirectory(${PIO_USB_PATH} pio_usb)

add_executable(rp2040_midi_hub
    main.c
    usb_descriptors.c
)

target_include_directories(rp2040_midi_hub PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
)

target_link_libraries(rp2040_midi_hub PRIVATE
    pico_stdlib
    pico_multicore
    hardware_uart
    hardware_clocks
    tinyusb_device
    tinyusb_host
    tinyusb_board
    pico_pio_usb
)

pico_add_extra_outputs(rp2040_midi_hub)

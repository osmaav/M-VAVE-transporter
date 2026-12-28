#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/clocks.h"
#include "hardware/uart.h"

#include "pio_usb.h"
#include "tusb.h"

#define HOST_PIN_DP   2   // D+ на GP2, D- автоматически на GP3
#define UART_ID       uart0
#define UART_TX_PIN   0   // Выход TRS 3.5 мм Tip (через резистор 220 Ом)
#define UART_RX_PIN   1
#define MIDI_BAUD     31250

// =========================================================================
// ЯДРО 1 (Core 1): Выделенный USB-Host (PIO-USB) для опроса SMK-25
// =========================================================================
void core1_main(void) {
    sleep_ms(50);

    pio_usb_configuration_t pio_cfg = PIO_USB_DEFAULT_CONFIG;
    pio_cfg.pin_dp = HOST_PIN_DP;
    tuh_configure(1, TUH_CFGID_RPI_PIO_USB_CONFIGURATION, &pio_cfg);

    tuh_init(1);

    while (true) {
        tuh_task();
    }
}

// Колбэк приёма MIDI-пакетов от SMK-25 (выполняется на Core 1)
void tuh_midi_rx_cb(uint8_t dev_addr, uint32_t num_packets) {
    (void) num_packets;

    uint8_t packet[4];
    while (tuh_midi_packet_read(dev_addr, packet)) {
        uint32_t packed = ((uint32_t)packet[0] << 24) |
                          ((uint32_t)packet[1] << 16) |
                          ((uint32_t)packet[2] << 8)  |
                          ((uint32_t)packet[3]);

        if (multicore_fifo_wready()) {
            multicore_fifo_push_blocking(packed);
        }
    }
}

// =========================================================================
// ЯДРО 0 (Core 0): USB-Device (FM-1) + UART TRS 3.5 мм
// =========================================================================
int main(void) {
    // Частота 120 МГц обязательна для стабильной работы PIO-USB
    set_sys_clock_khz(120000, true);
    sleep_ms(10);

    // Инициализация UART0 для TRS 3.5 мм (31250 бод)
    uart_init(UART_ID, MIDI_BAUD);
    gpio_set_function(UART_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(UART_RX_PIN, GPIO_FUNC_UART);

    // Запуск USB-Host на втором ядре (Core 1)
    multicore_reset_core1();
    multicore_launch_core1(core1_main);

    // Инициализация USB-Device на первом ядре (Core 0)
    tud_init(0);

    while (true) {
        tud_task();

        while (multicore_fifo_rvalid()) {
            uint32_t raw = multicore_fifo_pop_blocking();
            uint8_t packet[4] = {
                (raw >> 24) & 0xFF,
                (raw >> 16) & 0xFF,
                (raw >> 8)  & 0xFF,
                raw & 0xFF
            };

            // 1. Отправка в M-VAVE FM-1 по USB-C
            if (tud_midi_mounted()) {
                tud_midi_packet_write(packet);
            }

            // 2. Извлечение чистых MIDI-байтов и отправка в TRS 3.5 мм
            uint8_t cin = packet[0] & 0x0F;
            uint8_t len = 0;
            switch (cin) {
                case 0x5: case 0xF: len = 1; break;
                case 0x2: case 0x6: case 0xC: case 0xD: len = 2; break;
                case 0x3: case 0x4: case 0x7: case 0x8:
                case 0x9: case 0xA: case 0xB: case 0xE: len = 3; break;
                default: len = 0; break;
            }
            if (len > 0) {
                uart_write_blocking(UART_ID, &packet[1], len);
            }
        }
    }
}
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/clocks.h"
#include "hardware/uart.h"

#include "pio_usb.h"
#include "tusb.h"

#define HOST_PIN_DP   2   // D+ на GP2, D- автоматически на GP3
#define UART_ID       uart0
#define UART_TX_PIN   0   // Выход TRS 3.5 мм Tip (через резистор 220 Ом)
#define UART_RX_PIN   1
#define MIDI_BAUD     31250

// =========================================================================
// ЯДРО 1 (Core 1): Выделенный USB-Host (PIO-USB) для опроса SMK-25
// =========================================================================
void core1_main(void) {
    sleep_ms(50);

    pio_usb_configuration_t pio_cfg = PIO_USB_DEFAULT_CONFIG;
    pio_cfg.pin_dp = HOST_PIN_DP;
    tuh_configure(1, TUH_CFGID_RPI_PIO_USB_CONFIGURATION, &pio_cfg);

    tuh_init(1);

    while (true) {
        tuh_task();
    }
}

// Колбэк приёма MIDI-пакетов от SMK-25 (выполняется на Core 1)
void tuh_midi_rx_cb(uint8_t dev_addr, uint32_t num_packets) {
    (void) num_packets;

    uint8_t packet[4];
    while (tuh_midi_packet_read(dev_addr, packet)) {
        uint32_t packed = ((uint32_t)packet[0] << 24) |
                          ((uint32_t)packet[1] << 16) |
                          ((uint32_t)packet[2] << 8)  |
                          ((uint32_t)packet[3]);

        if (multicore_fifo_wready()) {
            multicore_fifo_push_blocking(packed);
        }
    }
}

// =========================================================================
// ЯДРО 0 (Core 0): USB-Device (FM-1) + UART TRS 3.5 мм
// =========================================================================
int main(void) {
    // Частота 120 МГц обязательна для стабильной работы PIO-USB
    set_sys_clock_khz(120000, true);
    sleep_ms(10);

    // Инициализация UART0 для TRS 3.5 мм (31250 бод)
    uart_init(UART_ID, MIDI_BAUD);
    gpio_set_function(UART_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(UART_RX_PIN, GPIO_FUNC_UART);

    // Запуск USB-Host на втором ядре (Core 1)
    multicore_reset_core1();
    multicore_launch_core1(core1_main);

    // Инициализация USB-Device на первом ядре (Core 0)
    tud_init(0);

    while (true) {
        tud_task();

        while (multicore_fifo_rvalid()) {
            uint32_t raw = multicore_fifo_pop_blocking();
            uint8_t packet[4] = {
                (raw >> 24) & 0xFF,
                (raw >> 16) & 0xFF,
                (raw >> 8)  & 0xFF,
                raw & 0xFF
            };

            // 1. Отправка в M-VAVE FM-1 по USB-C
            if (tud_midi_mounted()) {
                tud_midi_packet_write(packet);
            }

            // 2. Извлечение чистых MIDI-байтов и отправка в TRS 3.5 мм
            uint8_t cin = packet[0] & 0x0F;
            uint8_t len = 0;
            switch (cin) {
                case 0x5: case 0xF: len = 1; break;
                case 0x2: case 0x6: case 0xC: case 0xD: len = 2; break;
                case 0x3: case 0x4: case 0x7: case 0x8:
                case 0x9: case 0xA: case 0xB: case 0xE: len = 3; break;
                default: len = 0; break;
            }
            if (len > 0) {
                uart_write_blocking(UART_ID, &packet[1], len);
            }
        }
    }
}

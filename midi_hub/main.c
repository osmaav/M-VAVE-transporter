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

// Колбэк приёма MIDI-потока от SMK-25 (выполняется на Core 1)
void tuh_midi_rx_cb(uint8_t idx, uint32_t num_packets) {
    (void) num_packets;

    uint8_t cable_num = 0;
    uint8_t buffer[48];
    uint32_t bytes_read = 0;

    while ((bytes_read = tuh_midi_stream_read(idx, &cable_num, buffer, sizeof(buffer))) > 0) {
        for (uint32_t i = 0; i < bytes_read; i++) {
            // Передаём каждый MIDI-байт и номер кабеля в Core 0 через FIFO
            uint32_t word = ((uint32_t)cable_num << 8) | buffer[i];
            if (multicore_fifo_wready()) {
                multicore_fifo_push_blocking(word);
            }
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
            uint32_t word = multicore_fifo_pop_blocking();
            uint8_t cable_num = (word >> 8) & 0x0F;
            uint8_t midi_byte = word & 0xFF;

            // 1. Отправка в M-VAVE FM-1 по USB-C
            if (tud_midi_mounted()) {
                tud_midi_stream_write(cable_num, &midi_byte, 1);
            }

            // 2. Дублирование на выход TRS 3.5 мм (UART)
            uart_write_blocking(UART_ID, &midi_byte, 1);
        }
    }
}

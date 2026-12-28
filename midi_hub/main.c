#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/clocks.h"
#include "hardware/uart.h"
#include "hardware/sync.h"

#include "pio_usb.h"
#include "tusb.h"

#define HOST_PIN_DP   2     // D+ на GP2, D- автоматически на GP3
#define UART_ID       uart0
#define UART_TX_PIN   0     // Выход TRS 3.5 мм Tip (через резистор 220 Ом)
#define UART_RX_PIN   1
#define MIDI_BAUD     31250
#define WS2812_PIN    16    // Встроенный RGB-светодиод на Waveshare RP2040-Zero

// Флаги состояния USB-Host для индикации на Core 0
static volatile bool host_mounted = false;
static volatile uint8_t host_dev_addr = 0;
static volatile bool led_dirty = true;

// =========================================================================
// Драйвер встроенного WS2812 (GP16) для частоты процессора 120 МГц
// =========================================================================
static inline void ws2812_send_bit(bool bit) {
    // 1 такт на 120 МГц = 8.33 нс.
    // T1H ~ 800 нс (96 тактов), T0H ~ 400 нс (48 тактов)
    gpio_put(WS2812_PIN, 1);
    if (bit) {
        for (volatile int i = 0; i < 14; i++) __asm volatile("nop");
        gpio_put(WS2812_PIN, 0);
        for (volatile int i = 0; i < 7; i++) __asm volatile("nop");
    } else {
        for (volatile int i = 0; i < 6; i++) __asm volatile("nop");
        gpio_put(WS2812_PIN, 0);
        for (volatile int i = 0; i < 15; i++) __asm volatile("nop");
    }
}

static void ws2812_set_rgb(uint8_t r, uint8_t g, uint8_t b) {
    // Ограничение яркости (~15%), чтобы светодиод не слепил
    r >>= 3;
    g >>= 3;
    b >>= 3;

    // Порядок передачи для WS2812: GRB (24 бита)
    uint32_t grb = ((uint32_t)g << 16) | ((uint32_t)r << 8) | (uint32_t)b;

    uint32_t irq_state = save_and_disable_interrupts();
    for (int i = 23; i >= 0; i--) {
        ws2812_send_bit((grb >> i) & 1);
    }
    restore_interrupts(irq_state);
    sleep_us(60); // Сигнал сброса (Reset > 50 мкс)
}

// =========================================================================
// ЯДРО 1 (Core 1): USB-Host (PIO-USB) — приём от SMK-25 и возврат от FM-1
// =========================================================================
void core1_main(void) {
    sleep_ms(50);

    pio_usb_configuration_t pio_cfg = PIO_USB_DEFAULT_CONFIG;
    pio_cfg.pin_dp = HOST_PIN_DP;
    tuh_configure(1, TUH_CFGID_RPI_PIO_USB_CONFIGURATION, &pio_cfg);

    tusb_rhport_init_t host_init = {
        .role = TUSB_ROLE_HOST,
        .speed = TUSB_SPEED_FULL
    };
    tusb_init(1, &host_init);

    while (true) {
        tuh_task();

        // Обработка обратного трафика из Core 0 (FM-1 -> SMK-25)
        while (multicore_fifo_rvalid()) {
            uint32_t raw = multicore_fifo_pop_blocking();
            if (host_mounted && host_dev_addr != 0) {
                uint8_t packet[4] = {
                    (raw >> 24) & 0xFF,
                    (raw >> 16) & 0xFF,
                    (raw >> 8)  & 0xFF,
                    raw & 0xFF
                };
                tuh_midi_packet_write(host_dev_addr, packet);
            }
        }
    }
}

// Колбэк при подключении SMK-25 (Core 1)
void tuh_midi_mount_cb(uint8_t dev_addr, uint8_t in_ep, uint8_t out_ep, uint8_t num_cables_rx, uint16_t num_cables_tx) {
    (void) in_ep; (void) out_ep; (void) num_cables_rx; (void) num_cables_tx;
    host_dev_addr = dev_addr;
    host_mounted = true;
    led_dirty = true;
}

// Колбэк при отключении SMK-25 (Core 1)
void tuh_midi_unmount_cb(uint8_t dev_addr, uint8_t instance) {
    (void) dev_addr; (void) instance;
    host_mounted = false;
    host_dev_addr = 0;
    led_dirty = true;
}

// Колбэк приёма MIDI-пакетов от SMK-25 (Core 1 -> Core 0)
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
// ЯДРО 0 (Core 0): USB-Device (FM-1) + UART TRS 3.5 мм + LED индикация
// =========================================================================
int main(void) {
    // Частота 120 МГц обязательна для стабильной работы PIO-USB и таймингов WS2812
    set_sys_clock_khz(120000, true);
    sleep_ms(10);

    // Инициализация пина светодиода WS2812
    gpio_init(WS2812_PIN);
    gpio_set_dir(WS2812_PIN, GPIO_OUT);
    gpio_put(WS2812_PIN, 0);
    ws2812_set_rgb(255, 0, 0); // Красный при старте

    // Инициализация UART0 для TRS 3.5 мм (31250 бод)
    uart_init(UART_ID, MIDI_BAUD);
    gpio_set_function(UART_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(UART_RX_PIN, GPIO_FUNC_UART);

    // Запуск USB-Host на втором ядре (Core 1)
    multicore_reset_core1();
    multicore_launch_core1(core1_main);

    // Инициализация USB-Device на первом ядре (Core 0)
    tusb_rhport_init_t dev_init = {
        .role = TUSB_ROLE_DEVICE,
        .speed = TUSB_SPEED_FULL
    };
    tusb_init(0, &dev_init);

    uint32_t last_flash_ms = 0;
    bool flash_active = false;

    while (true) {
        tud_task();

        // 1. Прямой поток: SMK-25 (из Core 1) -> FM-1 (USB-C) + TRS 3.5 мм
        while (multicore_fifo_rvalid()) {
            uint32_t raw = multicore_fifo_pop_blocking();
            uint8_t packet[4] = {
                (raw >> 24) & 0xFF,
                (raw >> 16) & 0xFF,
                (raw >> 8)  & 0xFF,
                raw & 0xFF
            };

            if (tud_midi_mounted()) {
                tud_midi_packet_write(packet);
            }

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

            // Зеленая вспышка при передаче нот/CC от SMK-25
            ws2812_set_rgb(0, 255, 0);
            last_flash_ms = to_ms_since_boot(get_absolute_time());
            flash_active = true;
        }

        // 2. Обратный поток: FM-1 (USB-C) -> SMK-25 (через Core 1)
        if (tud_midi_mounted() && tud_midi_available()) {
            uint8_t rx_packet[4];
            while (tud_midi_packet_read(rx_packet)) {
                uint32_t packed = ((uint32_t)rx_packet[0] << 24) |
                                  ((uint32_t)rx_packet[1] << 16) |
                                  ((uint32_t)rx_packet[2] << 8)  |
                                  ((uint32_t)rx_packet[3]);

                if (multicore_fifo_wready()) {
                    multicore_fifo_push_blocking(packed);
                }

                // Фиолетовая вспышка при приеме Clock/CC от FM-1 (не чаще раза в 40 мс, чтобы Clock не забивал светодиод)
                uint32_t now = to_ms_since_boot(get_absolute_time());
                if (!flash_active || (now - last_flash_ms > 40)) {
                    ws2812_set_rgb(180, 0, 255);
                    last_flash_ms = now;
                    flash_active = true;
                }
            }
        }

        // 3. Возврат базового цвета светодиода после вспышки активности
        if (flash_active && (to_ms_since_boot(get_absolute_time()) - last_flash_ms > 30)) {
            flash_active = false;
            led_dirty = true;
        }

        // 4. Отображение базового статуса подключения
        if (led_dirty) {
            led_dirty = false;
            if (host_mounted) {
                ws2812_set_rgb(0, 120, 255); // Голубой: SMK-25 подключена
            } else {
                ws2812_set_rgb(255, 0, 0);   // Красный: ожидание SMK-25
            }
        }
    }
}

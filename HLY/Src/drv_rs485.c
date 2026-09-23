#include "drv_rs485.h"
#include "drv_gpio.h"

static void rs485_begin_tx(void)
{
    uint32_t cycles;

    drv_rs485_transmit_mode();
    /* 在发送第一个起始位之前，留出时间让外部收发器完成使能。
     * 按当前时钟执行至少 10 微秒的空操作，循环本身还会增加少量延时。
     * 不依赖 SysTick，因此在串口临界区内也能正常工作。
     */
    cycles = SystemCoreClock / 100000U;
    while(cycles-- > 0U) {
        __NOP();
    }
}

drv_uart_status_t drv_rs485_init(uint32_t baudrate)
{
    return drv_uart_init(DRV_UART_RS485, baudrate,
                         rs485_begin_tx, drv_rs485_receive_mode);
}

drv_uart_status_t drv_rs485_send(const uint8_t *data, size_t length)
{
    return drv_uart_send(DRV_UART_RS485, data, length);
}

uint8_t drv_rs485_tx_busy(void)
{
    return drv_uart_tx_busy(DRV_UART_RS485);
}

drv_uart_status_t drv_rs485_abort_tx(void)
{
    return drv_uart_abort_tx(DRV_UART_RS485);
}

size_t drv_rs485_read(uint8_t *data, size_t capacity)
{
    return drv_uart_read(DRV_UART_RS485, data, capacity);
}

size_t drv_rs485_available(void)
{
    return drv_uart_available(DRV_UART_RS485);
}

void drv_rs485_rx_clear(void)
{
    drv_uart_rx_clear(DRV_UART_RS485);
}

drv_uart_status_t drv_rs485_get_stats(drv_uart_stats_t *stats)
{
    return drv_uart_get_stats(DRV_UART_RS485, stats);
}

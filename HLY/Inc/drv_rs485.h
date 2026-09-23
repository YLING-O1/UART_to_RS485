#ifndef UART_TO_RS485_DRV_RS485_H
#define UART_TO_RS485_DRV_RS485_H

#include "drv_uart.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DRV_RS485_DEFAULT_BAUDRATE 115200U

/* USART0 使用 8N1：PB6 发送、PB7 接收、PB5 控制 /RE 和 DE；在 GPIO 和时钟初始化后调用。
 * 默认处于接收状态；不包含 Modbus 分帧、CRC 校验或自动转发功能。
 */
drv_uart_status_t drv_rs485_init(uint32_t baudrate);
/* DMA 异步发送：复制最多 DRV_UART_TX_BUFFER_SIZE 字节，经过短暂的 DE 建立延时后立即返回。
 * 发送忙、参数无效或发送长度为零时，不切换 DE 电平。
 * DMA 搬完最后一个字节后继续等待 USART 的 TC 中断，再将 PB5 拉低恢复接收。
 * 总线为半双工，发送前需与对端协调，避免同时驱动总线。
 */
drv_uart_status_t drv_rs485_send(const uint8_t *data, size_t length);
uint8_t drv_rs485_tx_busy(void);
drv_uart_status_t drv_rs485_abort_tx(void);
size_t drv_rs485_read(uint8_t *data, size_t capacity);
size_t drv_rs485_available(void);
void drv_rs485_rx_clear(void);
drv_uart_status_t drv_rs485_get_stats(drv_uart_stats_t *stats);

#ifdef __cplusplus
}
#endif

#endif /* UART_TO_RS485_DRV_RS485_H */

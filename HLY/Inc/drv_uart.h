#ifndef UART_TO_RS485_DRV_UART_H
#define UART_TO_RS485_DRV_UART_H

#include "gd32e23x.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DRV_UART_DEFAULT_BAUDRATE 115200U
#define DRV_UART_RX_BUFFER_SIZE  256U /* 环形缓冲区实际可用容量为 255 字节。 */
#define DRV_UART_TX_BUFFER_SIZE  256U /* 单次发送的最大字节数。 */
#define DRV_UART_RX_DMA_BUFFER_SIZE 256U /* 可容纳一帧完整 Modbus RTU ADU 的循环 DMA 缓冲区。 */

/* DMA 控制器错误不属于 USART_STAT 标志，使用独立的高位通知接收回调。 */
#define DRV_UART_ERROR_DMA       0x80000000U

typedef enum {
    DRV_UART_RS485 = 0, /* USART0，使用 PB6/PB7；请通过 drv_rs485 接口操作。 */
    DRV_UART_TTL,       /* USART1，使用 PA2/PA3。 */
    DRV_UART_PORT_COUNT
} drv_uart_port_t;

typedef enum {
    DRV_UART_OK = 0,
    DRV_UART_BUSY,
    DRV_UART_INVALID_ARGUMENT,
    DRV_UART_NOT_READY
} drv_uart_status_t;

typedef struct {
    uint32_t rx_overflow; /* 软件环形缓冲区已满而丢弃的新字节数。 */
    uint32_t rx_errors;   /* USART 或 DMA 接收错误事件计数。 */
    uint32_t tx_errors;   /* DMA 发送错误事件计数。 */
} drv_uart_stats_t;

typedef void (*drv_uart_tx_hook_t)(void);

typedef enum {
    DRV_UART_8N1 = 0,
    DRV_UART_8N2,
    DRV_UART_8E1,
    DRV_UART_8O1
} drv_uart_format_t;

/* 接收回调在 USART/DMA 中断内执行；错误位为 USART_STAT 标志或 DRV_UART_ERROR_DMA。
 * has_data 为 0 表示仅有错误事件。注册回调后不再写入字节流环形缓冲区。
 * 为保留 RTU 帧内时序，未满 256 字节的数据在 UART 空闲中断中成批提交；
 * 回调必须短小，禁止阻塞、发送和重入驱动。
 */
typedef void (*drv_uart_rx_hook_t)(drv_uart_port_t port, uint8_t byte,
                                   uint8_t has_data, uint32_t errors);
drv_uart_status_t drv_uart_set_rx_hook(drv_uart_port_t port, drv_uart_rx_hook_t hook);
/* 仅在初始化阶段、线路空闲时调用；不允许发送过程中切换格式。 */
drv_uart_status_t drv_uart_set_format(drv_uart_port_t port, drv_uart_format_t format);
/* 接收器正在采样字符或存在尚未读取的硬件字节时返回 1。 */
uint8_t drv_uart_rx_active(drv_uart_port_t port);

/* 在 drv_gpio_init()/drv_clock_init() 之后调用。初始化格式为 8N1，可在空闲时通过
 * drv_uart_set_format() 改为 8N2/8E1/8O1。无 RTS/CTS 硬件流控；接收使用循环 DMA，
 * 由半满、全满和串口空闲中断提交数据，发送使用普通 DMA，并由 TC 中断确认线缆发送完成；
 * 拒绝硬件分频范围无法表示的波特率。
 * TTL 初始化：drv_uart_init(DRV_UART_TTL, 115200U, NULL, NULL)。
 * RS485 初始化：使用 drv_rs485_init() 注册收发方向控制回调。
 * 回调在中断被屏蔽时或中断服务函数中执行：禁止阻塞、输出日志或重入。
 * 初始化和中止发送时也会调用 tx_end，以恢复空闲状态。
 * 重新初始化会丢弃接收数据并清空统计；发送忙时不允许重新初始化。
 */
drv_uart_status_t drv_uart_init(drv_uart_port_t port, uint32_t baudrate,
                               drv_uart_tx_hook_t tx_begin,
                               drv_uart_tx_hook_t tx_end);

/* 复制 0～256 字节；返回 OK 后，调用者可立即复用原数据缓冲区。
 * OK 仅表示已接受发送请求，不代表已发送完毕；忙或参数无效时不改变总线状态。
 * 长度为零时不执行任何操作，此时 data 可以为 NULL；每个端口仅允许一个待完成发送。
 * 必须开启 DMA 和 USART 中断才能继续发送；函数不进行轮询等待。
 */
drv_uart_status_t drv_uart_send(drv_uart_port_t port, const uint8_t *data,
                               size_t length);
uint8_t drv_uart_tx_busy(drv_uart_port_t port);
/* 主动恢复接口：会截断正在发送的帧，并可能丢失硬件中尚未读取的接收字节。
 * 保留软件缓冲区中的接收数据，并恢复空闲时的收发方向。
 */
drv_uart_status_t drv_uart_abort_tx(drv_uart_port_t port);

/* 供主循环调用，仅允许单个消费者读取；读取操作不阻塞，返回实际复制的字节数。
 * 数据为二进制字节流，不以空字符结尾，也不进行协议解析或分帧。
 */
size_t drv_uart_read(drv_uart_port_t port, uint8_t *data, size_t capacity);
size_t drv_uart_available(drv_uart_port_t port);
void drv_uart_rx_clear(drv_uart_port_t port);
drv_uart_status_t drv_uart_get_stats(drv_uart_port_t port, drv_uart_stats_t *stats);

/* 仅供 gd32e23x_it.c 中的 USART0/USART1_IRQHandler 调用。 */
void drv_uart_irq_handler(drv_uart_port_t port);
/* 仅供对应 DMA 共享中断调用；函数内部会核对本端口通道的中断标志。 */
void drv_uart_dma_tx_irq_handler(drv_uart_port_t port);
void drv_uart_dma_rx_irq_handler(drv_uart_port_t port);

#ifdef __cplusplus
}
#endif

#endif /* UART_TO_RS485_DRV_UART_H */

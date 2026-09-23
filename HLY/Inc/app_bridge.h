#ifndef UART_TO_RS485_APP_BRIDGE_H
#define UART_TO_RS485_APP_BRIDGE_H

#include "drv_uart.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 以下时间均以毫秒为单位，默认面向两路 115200、8N1 串口。
 * 合并短时连续输入，减少逐字节切换方向；缓冲区满时不再等待合并。
 * 这些间隔不是协议帧边界，也不是精确的总线空闲检测。
 */
#define APP_BRIDGE_TTL_COALESCE_MS  2U
#define APP_BRIDGE_RS485_GUARD_MS   2U
/* 默认单次最多 256 字节，正常发送约需 23 毫秒。
 * 若降低波特率，须相应增大此超时，覆盖完整一批数据的发送时间。
 */
#define APP_BRIDGE_TX_TIMEOUT_MS    100U

typedef struct {
    uint32_t ttl_to_rs485_bytes; /* 已被发送驱动接受的字节数，不代表对端已收到。 */
    uint32_t rs485_to_ttl_bytes;
    uint32_t rs485_tx_timeouts;  /* 已中止的超时发送次数，可能仅发出了部分数据。 */
    uint32_t ttl_tx_timeouts;
    uint32_t send_errors;       /* 发送或中止请求失败次数，不包含 BUSY。 */
    drv_uart_status_t last_rs485_status;
    drv_uart_status_t last_ttl_status;
    size_t pending_to_rs485;    /* 应用层尚未提交的字节数，不含驱动内部缓存。 */
    size_t pending_to_ttl;
    drv_uart_stats_t ttl_rx;
    drv_uart_stats_t rs485_rx;
} app_bridge_stats_t;

/* 两路串口初始化成功后，在启动阶段调用一次；不重复初始化串口。
 * now_ms 为持续递增的毫秒时间，允许 uint32_t 自然回绕。
 * 此函数清空应用层暂存和统计，不清空驱动接收区，也不中止已有发送。
 * 初始化后，本模块独占两路串口的收发接口，不能同时运行其他收发业务。
 */
void app_bridge_init(uint32_t now_ms);

/* 在主循环频繁调用，建议至少每毫秒调用一次，不能从中断调用。
 * 双向转发原始二进制字节，不回显、不补 CRC、不解析或保留报文时间间隔。
 * 每方向额外暂存一批数据；忙时保留数据，缓存满时暂停读取对应驱动。
 * 无硬件流控，持续输入超过输出能力时，驱动接收区仍可能溢出。
 * RS485 收到数据或发送结束后留出保护间隔，但不能保证避免总线冲突；
 * 通信双方必须协调发送时机，不能依赖此模块实现多主仲裁或请求应答匹配。
 * 超时后中止当前发送，不自动重发可能已部分发出的数据，以免重复执行命令。
 */
void app_bridge_poll(uint32_t now_ms);

/* 在主循环读取统计；传入 NULL 时不操作。计数器允许自然回绕。 */
void app_bridge_get_stats(app_bridge_stats_t *stats);

#ifdef __cplusplus
}
#endif

#endif /* UART_TO_RS485_APP_BRIDGE_H */

#include "app_bridge.h"
#include "drv_rs485.h"
#include <string.h>

typedef struct {
    uint8_t data[DRV_UART_TX_BUFFER_SIZE];
    size_t length;
    uint32_t started_ms;
    uint8_t active;
} bridge_channel_t;

static bridge_channel_t to_rs485;
static bridge_channel_t to_ttl;
static app_bridge_stats_t counters;
static uint32_t last_bus_activity_ms;
static uint32_t last_ttl_input_ms;
static uint8_t initialized;

/* 无符号差值可跨越毫秒计数器的自然回绕。 */
static uint8_t elapsed(uint32_t now, uint32_t since, uint32_t interval)
{
    return (uint32_t)(now - since) >= interval;
}

static uint8_t tx_busy(drv_uart_port_t destination)
{
    return (DRV_UART_RS485 == destination) ? drv_rs485_tx_busy() :
                                           drv_uart_tx_busy(DRV_UART_TTL);
}

/* 返回 1 表示观察到当前批次结束或已成功中止。 */
static uint8_t finish_tx(bridge_channel_t *channel,
                         drv_uart_port_t destination, uint32_t now_ms)
{
    drv_uart_status_t status;
    if(!channel->active) {
        return 0U;
    }
    if(!tx_busy(destination)) {
        channel->active = 0U;
        return 1U;
    }
    if(!elapsed(now_ms, channel->started_ms, APP_BRIDGE_TX_TIMEOUT_MS)) {
        return 0U;
    }

    status = (DRV_UART_RS485 == destination) ? drv_rs485_abort_tx() :
                                              drv_uart_abort_tx(DRV_UART_TTL);
    if(DRV_UART_RS485 == destination) {
        counters.last_rs485_status = status;
    } else {
        counters.last_ttl_status = status;
    }
    if(DRV_UART_OK != status) {
        if(DRV_UART_BUSY != status) {
            ++counters.send_errors;
        }
        return 0U;
    }
    channel->active = 0U;
    if(DRV_UART_RS485 == destination) {
        ++counters.rs485_tx_timeouts;
    } else {
        ++counters.ttl_tx_timeouts;
    }
    return 1U;
}

static void submit_tx(bridge_channel_t *channel,
                      drv_uart_port_t destination, uint32_t now_ms)
{
    drv_uart_status_t status;
    if((0U == channel->length) || channel->active || tx_busy(destination)) {
        return;
    }
    status = (DRV_UART_RS485 == destination) ?
             drv_rs485_send(channel->data, channel->length) :
             drv_uart_send(DRV_UART_TTL, channel->data, channel->length);
    if(DRV_UART_RS485 == destination) {
        counters.last_rs485_status = status;
    } else {
        counters.last_ttl_status = status;
    }
    if(DRV_UART_OK == status) {
        if(DRV_UART_RS485 == destination) {
            counters.ttl_to_rs485_bytes += (uint32_t)channel->length;
        } else {
            counters.rs485_to_ttl_bytes += (uint32_t)channel->length;
        }
        /* 驱动已经复制数据，应用暂存区可继续接收下一批；失败则保留原数据。 */
        channel->length = 0U;
        channel->active = 1U;
        channel->started_ms = now_ms;
    } else if(DRV_UART_BUSY != status) {
        ++counters.send_errors;
    }
}

void app_bridge_init(uint32_t now_ms)
{
    memset(&to_rs485, 0, sizeof(to_rs485));
    memset(&to_ttl, 0, sizeof(to_ttl));
    memset(&counters, 0, sizeof(counters));
    last_bus_activity_ms = now_ms;
    last_ttl_input_ms = now_ms;
    initialized = 1U;
}

void app_bridge_poll(uint32_t now_ms)
{
    size_t count;
    if(!initialized) {
        return;
    }

    if(finish_tx(&to_rs485, DRV_UART_RS485, now_ms)) {
        /* 以主循环观察到完成的时刻计时，保守地延长接收保护间隔。 */
        last_bus_activity_ms = now_ms;
    }
    (void)finish_tx(&to_ttl, DRV_UART_TTL, now_ms);

    /* 先处理总线接收；即使应用缓存已满，只要驱动仍有未读数据就推迟发送。 */
    if(0U != drv_rs485_available()) {
        last_bus_activity_ms = now_ms;
    }
    count = drv_rs485_read(to_ttl.data + to_ttl.length,
                           sizeof(to_ttl.data) - to_ttl.length);
    if(0U != count) {
        to_ttl.length += count;
        last_bus_activity_ms = now_ms;
    }
    count = drv_uart_read(DRV_UART_TTL, to_rs485.data + to_rs485.length,
                          sizeof(to_rs485.data) - to_rs485.length);
    if(0U != count) {
        to_rs485.length += count;
        last_ttl_input_ms = now_ms;
    }

    /* TTL 可以全双工工作，总线接收数据无需等待合并即可发回 TTL。 */
    submit_tx(&to_ttl, DRV_UART_TTL, now_ms);
    if(elapsed(now_ms, last_bus_activity_ms, APP_BRIDGE_RS485_GUARD_MS) &&
       ((sizeof(to_rs485.data) == to_rs485.length) ||
        elapsed(now_ms, last_ttl_input_ms, APP_BRIDGE_TTL_COALESCE_MS))) {
        submit_tx(&to_rs485, DRV_UART_RS485, now_ms);
    }
}

void app_bridge_get_stats(app_bridge_stats_t *stats)
{
    if(NULL == stats) {
        return;
    }
    *stats = counters;
    stats->pending_to_rs485 = to_rs485.length;
    stats->pending_to_ttl = to_ttl.length;
    (void)drv_uart_get_stats(DRV_UART_TTL, &stats->ttl_rx);
    (void)drv_rs485_get_stats(&stats->rs485_rx);
}

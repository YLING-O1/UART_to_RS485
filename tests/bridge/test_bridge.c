#include "app_bridge.h"
#include "drv_rs485.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint8_t rx[DRV_UART_RX_BUFFER_SIZE - 1U];
    size_t count;
    uint8_t busy;
    drv_uart_status_t next_status;
    uint8_t sent[8192];
    size_t sent_count;
    unsigned aborts;
    drv_uart_stats_t stats;
} mock_port_t;

static mock_port_t ports[DRV_UART_PORT_COUNT];

static void reset(uint32_t now)
{
    memset(ports, 0, sizeof(ports));
    app_bridge_init(now);
}

static void receive(drv_uart_port_t port, const uint8_t *data, size_t length)
{
    mock_port_t *p = &ports[port];
    assert(length <= sizeof(p->rx) - p->count);
    memcpy(p->rx + p->count, data, length);
    p->count += length;
}

size_t drv_uart_read(drv_uart_port_t port, uint8_t *data, size_t capacity)
{
    mock_port_t *p = &ports[port];
    size_t n = capacity < p->count ? capacity : p->count;
    memcpy(data, p->rx, n);
    p->count -= n;
    memmove(p->rx, p->rx + n, p->count);
    return n;
}

drv_uart_status_t drv_uart_send(drv_uart_port_t port, const uint8_t *data,
                               size_t length)
{
    mock_port_t *p = &ports[port];
    drv_uart_status_t status = p->next_status;
    p->next_status = DRV_UART_OK;
    assert(length && length <= DRV_UART_TX_BUFFER_SIZE);
    if(status != DRV_UART_OK) {
        return status;
    }
    if(p->busy) {
        return DRV_UART_BUSY;
    }
    assert(p->sent_count + length <= sizeof(p->sent));
    memcpy(p->sent + p->sent_count, data, length);
    p->sent_count += length;
    p->busy = 1U;
    return DRV_UART_OK;
}

uint8_t drv_uart_tx_busy(drv_uart_port_t port) { return ports[port].busy; }
drv_uart_status_t drv_uart_abort_tx(drv_uart_port_t port)
{
    ports[port].busy = 0U;
    ++ports[port].aborts;
    return DRV_UART_OK;
}
drv_uart_status_t drv_uart_get_stats(drv_uart_port_t port, drv_uart_stats_t *stats)
{
    *stats = ports[port].stats;
    return DRV_UART_OK;
}
size_t drv_rs485_available(void) { return ports[DRV_UART_RS485].count; }
size_t drv_rs485_read(uint8_t *data, size_t capacity)
{ return drv_uart_read(DRV_UART_RS485, data, capacity); }
drv_uart_status_t drv_rs485_send(const uint8_t *data, size_t length)
{ return drv_uart_send(DRV_UART_RS485, data, length); }
uint8_t drv_rs485_tx_busy(void) { return drv_uart_tx_busy(DRV_UART_RS485); }
drv_uart_status_t drv_rs485_abort_tx(void)
{ return drv_uart_abort_tx(DRV_UART_RS485); }
drv_uart_status_t drv_rs485_get_stats(drv_uart_stats_t *stats)
{ return drv_uart_get_stats(DRV_UART_RS485, stats); }

static void test_forward_and_guard(void)
{
    const uint8_t command[] = {0x00, 0xFF, 0x80, 0x01};
    const uint8_t reply[] = {0x81, 0x00, 0xFE};
    app_bridge_stats_t stats;
    reset(0U);
    receive(DRV_UART_TTL, command, sizeof(command));
    app_bridge_poll(0U);
    app_bridge_poll(1U);
    assert(ports[DRV_UART_RS485].sent_count == 0U);
    app_bridge_poll(2U);
    assert(ports[DRV_UART_RS485].sent_count == sizeof(command));
    assert(!memcmp(ports[DRV_UART_RS485].sent, command, sizeof(command)));

    /* 总线发送完成后，下一批 TTL 数据必须等待接收保护间隔。 */
    ports[DRV_UART_RS485].busy = 0U;
    receive(DRV_UART_TTL, command, sizeof(command));
    receive(DRV_UART_RS485, reply, sizeof(reply));
    app_bridge_poll(3U);
    assert(ports[DRV_UART_TTL].sent_count == sizeof(reply));
    assert(!memcmp(ports[DRV_UART_TTL].sent, reply, sizeof(reply)));
    receive(DRV_UART_RS485, reply, sizeof(reply));
    app_bridge_poll(4U);
    app_bridge_poll(5U);
    assert(ports[DRV_UART_RS485].sent_count == sizeof(command));
    app_bridge_poll(6U);
    assert(ports[DRV_UART_RS485].sent_count == 2U * sizeof(command));
    ports[DRV_UART_TTL].busy = 0U;
    app_bridge_poll(7U);
    assert(ports[DRV_UART_TTL].sent_count == 2U * sizeof(reply));
    ports[DRV_UART_TTL].stats.rx_overflow = 9U;
    ports[DRV_UART_RS485].stats.rx_errors = 3U;
    app_bridge_get_stats(&stats);
    assert(stats.ttl_to_rs485_bytes == 2U * sizeof(command));
    assert(stats.rs485_to_ttl_bytes == 2U * sizeof(reply));
    assert(stats.ttl_rx.rx_overflow == 9U && stats.rs485_rx.rx_errors == 3U);
    app_bridge_get_stats(NULL);
}

static void test_busy_and_failure(void)
{
    uint8_t data[255];
    uint8_t tail = 0xA5;
    app_bridge_stats_t stats;
    memset(data, 0xE3, sizeof(data));
    reset(0U);
    ports[DRV_UART_RS485].busy = 1U;
    receive(DRV_UART_TTL, data, sizeof(data));
    app_bridge_poll(0U);
    receive(DRV_UART_TTL, &tail, 1U);
    app_bridge_poll(1U);
    receive(DRV_UART_TTL, &tail, 1U);
    app_bridge_poll(2U);
    app_bridge_get_stats(&stats);
    assert(stats.pending_to_rs485 == 256U && ports[DRV_UART_TTL].count == 1U);

    /* 模拟检查空闲后，提交请求仍返回忙或其他错误，暂存数据不能丢失。 */
    ports[DRV_UART_RS485].busy = 0U;
    ports[DRV_UART_RS485].next_status = DRV_UART_BUSY;
    app_bridge_poll(3U);
    ports[DRV_UART_RS485].next_status = DRV_UART_NOT_READY;
    app_bridge_poll(4U);
    app_bridge_get_stats(&stats);
    assert(stats.pending_to_rs485 == 256U && stats.send_errors == 1U);
    app_bridge_poll(5U);
    assert(ports[DRV_UART_RS485].sent_count == 256U);
    assert(!memcmp(ports[DRV_UART_RS485].sent, data, sizeof(data)));
    assert(ports[DRV_UART_RS485].sent[255] == tail);
    app_bridge_poll(6U);
    ports[DRV_UART_RS485].busy = 0U;
    app_bridge_poll(7U);
    app_bridge_poll(9U);
    assert(ports[DRV_UART_RS485].sent_count == 257U);
    assert(ports[DRV_UART_RS485].sent[256] == tail);
}

static void test_timeout_and_wrap(void)
{
    const uint8_t byte = 0x42;
    app_bridge_stats_t stats;
    reset(UINT32_MAX - 1U);
    receive(DRV_UART_TTL, &byte, 1U);
    receive(DRV_UART_RS485, &byte, 1U);
    app_bridge_poll(UINT32_MAX - 1U);
    app_bridge_poll(UINT32_MAX);
    assert(ports[DRV_UART_RS485].sent_count == 0U);
    app_bridge_poll(0U);
    assert(ports[DRV_UART_RS485].sent_count == 1U);
    app_bridge_poll(97U);
    assert(ports[DRV_UART_TTL].aborts == 0U);
    app_bridge_poll(98U);
    assert(ports[DRV_UART_TTL].aborts == 1U);
    app_bridge_poll(99U);
    assert(ports[DRV_UART_RS485].aborts == 0U);
    app_bridge_poll(100U);
    app_bridge_poll(200U);
    app_bridge_get_stats(&stats);
    assert(stats.ttl_tx_timeouts == 1U && stats.rs485_tx_timeouts == 1U);
    assert(ports[DRV_UART_RS485].aborts == 1U);
    /* 不自动重发超时批次，避免重复执行对端命令。 */
    assert(ports[DRV_UART_RS485].sent_count == 1U);
    assert(ports[DRV_UART_TTL].sent_count == 1U);
}

static void test_long_stream(void)
{
    uint8_t expected[4096];
    uint32_t now = 0U;
    size_t i, offset = 0U;
    reset(now);
    for(i = 0; i < sizeof(expected); ++i) {
        expected[i] = (uint8_t)(i * 37U);
    }
    while(offset < sizeof(expected)) {
        size_t length = sizeof(expected) - offset;
        if(length > 173U) {
            length = 173U;
        }
        receive(DRV_UART_TTL, expected + offset, length);
        app_bridge_poll(now);
        app_bridge_poll(now + 2U);
        ports[DRV_UART_RS485].busy = 0U;
        app_bridge_poll(now + 3U);
        offset += length;
        now += 6U;
    }
    assert(ports[DRV_UART_RS485].sent_count == sizeof(expected));
    assert(!memcmp(ports[DRV_UART_RS485].sent, expected, sizeof(expected)));
}

int main(void)
{
    app_bridge_poll(0U); /* 尚未初始化时不访问驱动。 */
    assert(ports[0].sent_count == 0U && ports[1].sent_count == 0U);
    test_forward_and_guard();
    test_busy_and_failure();
    test_timeout_and_wrap();
    test_long_stream();
    puts("bridge tests passed");
    return 0;
}

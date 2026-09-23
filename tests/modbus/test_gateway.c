#include "app_modbus.h"
#include "drv_rs485.h"
#include "systick.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint32_t mock_mask;
static uint32_t now_us = 1000000U;
typedef struct {
    drv_uart_rx_hook_t hook;
    uint8_t data[256];
    size_t length;
    uint32_t started;
    uint32_t baud, char_us, t15_us, t35_us;
    unsigned sends, aborts;
    uint8_t busy, stuck, receiving;
    drv_uart_status_t failure;
} mock_port_t;
static mock_port_t ports[2];
static uint32_t completed_at[2];

uint32_t systick_micros(void) { return now_us; }
drv_uart_status_t drv_uart_init(drv_uart_port_t p, uint32_t baud,
                               drv_uart_tx_hook_t begin, drv_uart_tx_hook_t end)
{
    (void)begin; (void)end;
    assert(baud == (p == DRV_UART_TTL ? APP_MODBUS_TTL_BAUDRATE : APP_MODBUS_RS485_BAUDRATE));
    memset(&ports[p], 0, sizeof(ports[p]));
    ports[p].baud = baud;
    return DRV_UART_OK;
}
drv_uart_status_t drv_rs485_init(uint32_t baud)
{ return drv_uart_init(DRV_UART_RS485, baud, NULL, NULL); }
drv_uart_status_t drv_uart_set_format(drv_uart_port_t p, drv_uart_format_t format)
{
    assert(format == (p == DRV_UART_TTL ? APP_MODBUS_TTL_FORMAT : APP_MODBUS_RS485_FORMAT));
    uint32_t bits = format == DRV_UART_8N1 ? 10U : 11U;
    uint32_t baud = ports[p].baud;
    ports[p].char_us = (bits * 1000000U + baud - 1U) / baud;
    ports[p].t15_us = baud > 19200U ? 750U : (bits * 1500000U + baud - 1U) / baud;
    ports[p].t35_us = baud > 19200U ? 1750U : (bits * 3500000U + baud - 1U) / baud;
    return DRV_UART_OK;
}
drv_uart_status_t drv_uart_set_rx_hook(drv_uart_port_t p, drv_uart_rx_hook_t hook)
{ ports[p].hook = hook; return DRV_UART_OK; }
uint8_t drv_uart_rx_active(drv_uart_port_t p) { return ports[p].receiving; }
uint8_t drv_uart_tx_busy(drv_uart_port_t p)
{
    mock_port_t *port = &ports[p];
    if(port->busy && !port->stuck && (uint32_t)(now_us - port->started) >= port->length * port->char_us) {
        port->busy = 0U;
        completed_at[p] = now_us;
    }
    return port->busy;
}
uint8_t drv_rs485_tx_busy(void) { return drv_uart_tx_busy(DRV_UART_RS485); }
drv_uart_status_t drv_uart_send(drv_uart_port_t p, const uint8_t *data, size_t length)
{
    mock_port_t *port = &ports[p];
    if(port->failure != DRV_UART_OK) { return port->failure; }
    if(drv_uart_tx_busy(p)) { return DRV_UART_BUSY; }
    assert(length >= 4U && length <= 256U);
    assert(modbus_crc_valid(data, length));
    memcpy(port->data, data, length);
    port->length = length;
    port->busy = 1U;
    port->started = now_us;
    ++port->sends;
    return DRV_UART_OK;
}
drv_uart_status_t drv_rs485_send(const uint8_t *data, size_t length)
{ return drv_uart_send(DRV_UART_RS485, data, length); }
drv_uart_status_t drv_uart_abort_tx(drv_uart_port_t p)
{ ports[p].busy = 0U; ++ports[p].aborts; return DRV_UART_OK; }
drv_uart_status_t drv_rs485_abort_tx(void) { return drv_uart_abort_tx(DRV_UART_RS485); }

static size_t add_crc(uint8_t *data, size_t length)
{
    uint16_t crc = modbus_crc16(data, length);
    data[length++] = (uint8_t)crc;
    data[length++] = (uint8_t)(crc >> 8U);
    return length;
}
static app_modbus_stats_t stats(void)
{
    app_modbus_stats_t result;
    app_modbus_get_stats(&result);
    return result;
}
static void step(uint32_t us)
{
    while(us != 0U) {
        uint32_t n = us > 1000U ? 1000U : us;
        now_us += n;
        us -= n;
        app_modbus_poll();
    }
}
static void inject(drv_uart_port_t p, const uint8_t *data, size_t length)
{
    size_t i;
    for(i = 0U; i < length; ++i) {
        now_us += ports[p].char_us;
        ports[p].hook(p, data[i], 1U, 0U);
        app_modbus_poll();
    }
    step(ports[p].t35_us + 2250U);
}
static void request_read(void)
{
    uint8_t frame[8] = {1, 3, 0, 0, 0, 2};
    add_crc(frame, 6U);
    inject(DRV_UART_TTL, frame, sizeof(frame));
    step(8U * ports[DRV_UART_RS485].char_us + 3000U);
    assert(ports[DRV_UART_RS485].sends == 1U);
    assert(!memcmp(ports[DRV_UART_RS485].data, frame, sizeof(frame)));
    assert(stats().state == APP_MODBUS_WAIT_RESPONSE);
}
static void reply_read(uint8_t address)
{
    uint8_t frame[9] = {address, 3, 4, 0x12, 0x34, 0xAB, 0xCD};
    add_crc(frame, 7U);
    inject(DRV_UART_RS485, frame, sizeof(frame));
}

int main(int argc, char **argv)
{
    unsigned scenario = argc > 1 ? (unsigned)strtoul(argv[1], NULL, 10) : 0U;
    uint8_t frame[257] = {1, 6, 0, 1, 0x12, 0x34};
    app_modbus_stats_t s;
    if(scenario == 10U) { now_us = UINT32_MAX - 8000U; }
    app_modbus_poll();
    assert(app_modbus_init() == DRV_UART_OK);
    assert(app_modbus_init() == DRV_UART_BUSY);
    step((ports[0].t35_us > ports[1].t35_us ? ports[0].t35_us : ports[1].t35_us) + 1250U);
    switch(scenario) {
    case 0U: case 10U:
        request_read();
        reply_read(1U);
        step(3000U);
        assert(ports[DRV_UART_TTL].sends == 1U && ports[DRV_UART_TTL].length == 9U);
        assert(stats().state == APP_MODBUS_IDLE && stats().responses == 1U);
        assert(app_modbus_faults() == 0U);
        break;
    case 1U:
        request_read();
        reply_read(2U);
        assert(ports[DRV_UART_TTL].sends == 0U);
        assert(stats().unexpected_responses == 1U);
        reply_read(1U);
        step(3000U);
        assert(ports[DRV_UART_TTL].sends == 1U);
        break;
    case 2U:
        add_crc(frame, 6U);
        inject(DRV_UART_TTL, frame, 8U);
        step(3000U);
        /* 写请求不应在超时或迟到应答后重发。 */
        step(APP_MODBUS_RESPONSE_TIMEOUT_US);
        assert(stats().state == APP_MODBUS_RECOVERY);
        inject(DRV_UART_RS485, frame, 8U);
        assert(ports[DRV_UART_TTL].sends == 0U);
        step(APP_MODBUS_RECOVERY_US + 10000U);
        assert(ports[DRV_UART_RS485].sends == 1U);
        assert(ports[DRV_UART_TTL].data[1] == 0x86U && ports[DRV_UART_TTL].data[2] == 0x0BU);
        assert(stats().response_timeouts == 1U && stats().state == APP_MODBUS_IDLE);
        break;
    case 3U:
        frame[0] = 0U;
        add_crc(frame, 6U);
        inject(DRV_UART_TTL, frame, 8U);
        step(APP_MODBUS_BROADCAST_DELAY_US + 10000U);
        assert(ports[DRV_UART_RS485].sends == 1U && ports[DRV_UART_TTL].sends == 0U);
        assert(stats().broadcasts == 1U && stats().state == APP_MODBUS_IDLE);
        frame[1] = 3U;
        add_crc(frame, 6U);
        inject(DRV_UART_TTL, frame, 8U);
        assert(ports[DRV_UART_RS485].sends == 1U && ports[DRV_UART_TTL].sends == 0U);
        break;
    case 4U:
        add_crc(frame, 6U); frame[7] ^= 1U;
        inject(DRV_UART_TTL, frame, 8U);
        assert(ports[DRV_UART_RS485].sends == 0U && ports[DRV_UART_TTL].sends == 0U);
        assert(stats().crc_errors == 1U);
        request_read(); reply_read(1U); step(3000U);
        assert(stats().state == APP_MODBUS_IDLE);
        app_modbus_clear_faults();
        assert(app_modbus_faults() == 0U);
        app_modbus_clear_stats();
        assert(stats().crc_errors == 0U && stats().responses == 0U);
        break;
    case 5U:
        /* 未知单播功能码由透明网关交给从站解释，并按地址、功能码和 CRC 匹配应答。 */
        frame[1] = 0x41U;
        add_crc(frame, 6U); inject(DRV_UART_TTL, frame, 8U); step(3000U);
        assert(ports[DRV_UART_RS485].sends == 1U && stats().state == APP_MODBUS_WAIT_RESPONSE);
        inject(DRV_UART_RS485, frame, 8U); step(3000U);
        assert(ports[DRV_UART_TTL].sends == 1U && ports[DRV_UART_TTL].data[1] == 0x41U);
        frame[1] = 3U; frame[4] = frame[5] = 0U;
        add_crc(frame, 6U); inject(DRV_UART_TTL, frame, 8U); step(3000U);
        assert(ports[DRV_UART_RS485].sends == 1U && ports[DRV_UART_TTL].data[2] == 3U);
        assert(stats().invalid_requests == 1U);
        break;
    case 6U:
        ports[DRV_UART_RS485].stuck = 1U;
        add_crc(frame, 6U); inject(DRV_UART_TTL, frame, 8U);
        step(60000U + APP_MODBUS_RECOVERY_US + 10000U);
        assert(ports[DRV_UART_RS485].aborts == 1U && ports[DRV_UART_RS485].sends == 1U);
        assert(ports[DRV_UART_TTL].data[2] == 0x0AU && stats().tx_timeouts == 1U);
        break;
    case 7U:
        request_read();
        ports[DRV_UART_TTL].stuck = 1U;
        reply_read(1U); step(60000U);
        assert(ports[DRV_UART_TTL].aborts == 1U && stats().tx_timeouts == 1U);
        assert(stats().state == APP_MODBUS_IDLE);
        break;
    case 8U:
        request_read();
        modbus_exception(frame, 1U, 3U, 2U);
        inject(DRV_UART_RS485, frame, 5U); step(3000U);
        assert(!memcmp(ports[DRV_UART_TTL].data, frame, 5U));
        assert(stats().responses == 1U);
        break;
    case 9U:
        request_read();
        add_crc(frame, 6U); inject(DRV_UART_TTL, frame, 8U);
        assert(ports[DRV_UART_RS485].sends == 1U && stats().dropped_busy >= 1U);
        reply_read(1U); step(3000U);
        assert(ports[DRV_UART_RS485].sends == 1U && stats().state == APP_MODBUS_IDLE);
        break;
    case 11U:
        ports[DRV_UART_RS485].failure = DRV_UART_NOT_READY;
        add_crc(frame, 6U); inject(DRV_UART_TTL, frame, 8U);
        step(APP_MODBUS_RECOVERY_US + 10000U);
        assert(ports[DRV_UART_TTL].data[2] == 0x0AU && stats().driver_errors == 1U);
        break;
    case 12U:
        memset(frame, 0xFF, sizeof(frame));
        inject(DRV_UART_TTL, frame, sizeof(frame));
        assert(ports[DRV_UART_RS485].sends == 0U && stats().ttl_rx.overflows == 1U);
        request_read(); reply_read(1U); step(3000U);
        assert(stats().state == APP_MODBUS_IDLE);
        break;
    case 13U:
        /* 硬件错误发生在无数据中断中，也必须污染整帧并在静默后恢复。 */
        now_us += 3000U;
        ports[DRV_UART_TTL].hook(DRV_UART_TTL, 0U, 0U, 1U);
        add_crc(frame, 6U); inject(DRV_UART_TTL, frame, 8U);
        assert(ports[DRV_UART_RS485].sends == 0U && stats().ttl_rx.hardware_errors == 1U);
        assert(app_modbus_faults() & APP_MODBUS_FAULT_RX);
        request_read(); reply_read(1U); step(3000U);
        assert(stats().responses == 1U);
        break;
    case 14U:
        request_read();
        frame[0] = 1U; frame[1] = 3U; frame[2] = 2U; frame[3] = 0U; frame[4] = 1U;
        add_crc(frame, 5U); inject(DRV_UART_RS485, frame, 7U);
        assert(stats().unexpected_responses == 1U && ports[DRV_UART_TTL].sends == 0U);
        frame[2] = 4U; frame[5] = 0U; frame[6] = 2U;
        add_crc(frame, 7U); frame[8] ^= 1U;
        inject(DRV_UART_RS485, frame, 9U);
        assert(stats().crc_errors == 1U && ports[DRV_UART_TTL].sends == 0U);
        reply_read(1U); step(3000U);
        assert(stats().responses == 1U);
        break;
    case 15U:
        ports[DRV_UART_RS485].failure = DRV_UART_BUSY;
        add_crc(frame, 6U); inject(DRV_UART_TTL, frame, 8U);
        step(APP_MODBUS_BUS_WAIT_US + APP_MODBUS_RECOVERY_US + 10000U);
        assert(ports[DRV_UART_RS485].sends == 0U && ports[DRV_UART_TTL].data[2] == 0x0AU);
        assert(stats().state == APP_MODBUS_IDLE);
        break;
    case 16U:
        /* 125 个寄存器应答为 255 字节，必须一次提交，不能按短块切换 DE。 */
        frame[1] = 3U; frame[2] = frame[3] = frame[4] = 0U; frame[5] = 125U;
        add_crc(frame, 6U); inject(DRV_UART_TTL, frame, 8U); step(3000U);
        frame[2] = 250U;
        for(size_t i = 3U; i < 253U; ++i) { frame[i] = (uint8_t)i; }
        add_crc(frame, 253U); inject(DRV_UART_RS485, frame, 255U); step(30000U);
        assert(ports[DRV_UART_TTL].sends == 1U && ports[DRV_UART_TTL].length == 255U);
        assert(!memcmp(ports[DRV_UART_TTL].data, frame, 255U));
        assert(stats().state == APP_MODBUS_IDLE);
        break;
    case 17U:
        /* 帧内静默超过 t1.5 后，不能把剩余字节拼成请求。 */
        add_crc(frame, 6U);
        now_us += ports[DRV_UART_TTL].char_us;
        ports[DRV_UART_TTL].hook(DRV_UART_TTL, frame[0], 1U, 0U);
        step(ports[DRV_UART_TTL].t15_us + 1U);
        inject(DRV_UART_TTL, frame + 1U, 7U);
        assert(ports[DRV_UART_RS485].sends == 0U && stats().ttl_rx.timing_errors == 1U);
        request_read(); reply_read(1U); step(3000U);
        assert(stats().state == APP_MODBUS_IDLE);
        break;
    case 18U: {
        uint32_t deadline, final_byte_at;
        size_t response_size;
        /* 最后一字节在截止点前到达时，应等待 t3.5 封帧，不能在截止点误报超时。 */
        request_read();
        frame[0] = 1U; frame[1] = 3U; frame[2] = 4U;
        frame[3] = 0x12U; frame[4] = 0x34U; frame[5] = 0xABU; frame[6] = 0xCDU;
        response_size = add_crc(frame, 7U);
        deadline = completed_at[DRV_UART_RS485] + APP_MODBUS_RESPONSE_TIMEOUT_US;
        final_byte_at = deadline - 100U;
        now_us = final_byte_at - (uint32_t)response_size * ports[DRV_UART_RS485].char_us;
        for(size_t i = 0U; i < response_size; ++i) {
            now_us += ports[DRV_UART_RS485].char_us;
            ports[DRV_UART_RS485].hook(DRV_UART_RS485, frame[i], 1U, 0U);
            app_modbus_poll();
        }
        assert(now_us == final_byte_at && stats().state == APP_MODBUS_WAIT_RESPONSE);
        now_us = deadline;
        app_modbus_poll();
        assert(stats().state == APP_MODBUS_WAIT_RESPONSE && stats().response_timeouts == 0U);
        now_us = final_byte_at + ports[DRV_UART_RS485].t35_us;
        app_modbus_poll();
        step(9U * ports[DRV_UART_TTL].char_us + 4000U);
        assert(ports[DRV_UART_TTL].sends == 1U && stats().responses == 1U);
        assert(stats().response_timeouts == 0U && stats().state == APP_MODBUS_IDLE);
        break;
    }
    case 19U: {
        size_t request_size, response_size;
        /* 主循环尚未观察到发送完成时，从站可能已经返回短应答；这种及时帧仍应接受。 */
        frame[0] = 1U; frame[1] = 3U; frame[2] = frame[3] = frame[4] = 0U; frame[5] = 2U;
        request_size = add_crc(frame, 6U);
        for(size_t i = 0U; i < request_size; ++i) {
            now_us += ports[DRV_UART_TTL].char_us;
            ports[DRV_UART_TTL].hook(DRV_UART_TTL, frame[i], 1U, 0U);
            app_modbus_poll();
        }
        step(3000U);
        assert(stats().state == APP_MODBUS_TX_REQUEST && ports[DRV_UART_RS485].busy);

        now_us = ports[DRV_UART_RS485].started + (uint32_t)ports[DRV_UART_RS485].length * ports[DRV_UART_RS485].char_us;
        ports[DRV_UART_RS485].busy = 0U; /* 模拟 TC 中断先于主循环完成。 */
        frame[0] = 1U; frame[1] = 3U; frame[2] = 4U;
        frame[3] = 0x12U; frame[4] = 0x34U; frame[5] = 0xABU; frame[6] = 0xCDU;
        response_size = add_crc(frame, 7U);
        for(size_t i = 0U; i < response_size; ++i) {
            now_us += ports[DRV_UART_RS485].char_us;
            ports[DRV_UART_RS485].hook(DRV_UART_RS485, frame[i], 1U, 0U);
        }
        now_us += ports[DRV_UART_RS485].t35_us;
        app_modbus_poll();
        assert(stats().state == APP_MODBUS_WAIT_RESPONSE);
        app_modbus_poll();
        step(4000U);
        assert(ports[DRV_UART_TTL].sends == 1U && stats().responses == 1U);
        assert(stats().unexpected_responses == 0U && stats().state == APP_MODBUS_IDLE);
        break;
    }
    case 20U:
        /* 不同速率/格式下，最长寄存器应答必须完整往返且不可提前发送超时。 */
        frame[0] = 1U; frame[1] = 3U;
        frame[2] = frame[3] = frame[4] = 0U; frame[5] = 125U;
        add_crc(frame, 6U);
        inject(DRV_UART_TTL, frame, 8U);
        step(8U * ports[DRV_UART_RS485].char_us + 3000U);
        assert(stats().state == APP_MODBUS_WAIT_RESPONSE);
        assert(ports[DRV_UART_RS485].sends == 1U);
        assert(!memcmp(ports[DRV_UART_RS485].data, frame, 8U));
        frame[2] = 250U;
        for(size_t i = 3U; i < 253U; ++i) { frame[i] = (uint8_t)i; }
        add_crc(frame, 253U);
        inject(DRV_UART_RS485, frame, 255U);
        step(255U * ports[DRV_UART_TTL].char_us + 4000U);
        assert(ports[DRV_UART_TTL].sends == 1U && ports[DRV_UART_TTL].length == 255U);
        assert(!memcmp(ports[DRV_UART_TTL].data, frame, 255U));
        assert(stats().state == APP_MODBUS_IDLE && app_modbus_faults() == 0U);
        break;
    case 21U:
        /* 各参数组合的两侧都必须在校验错误后整帧丢弃，并能重新完成事务。 */
        add_crc(frame, 6U);
        ports[DRV_UART_TTL].hook(DRV_UART_TTL, 0U, 0U, 1U);
        inject(DRV_UART_TTL, frame, 8U);
        assert(stats().ttl_rx.hardware_errors == 1U && ports[DRV_UART_RS485].sends == 0U);
        request_read();
        ports[DRV_UART_RS485].hook(DRV_UART_RS485, 0U, 0U, 1U);
        reply_read(1U);
        assert(stats().rs485_rx.hardware_errors == 1U && ports[DRV_UART_TTL].sends == 0U);
        reply_read(1U);
        step(9U * ports[DRV_UART_TTL].char_us + 4000U);
        assert(stats().responses == 1U && stats().state == APP_MODBUS_IDLE);
        break;
    default:
        assert(0);
    }
    s = stats();
    assert(mock_mask == 0U);
    app_modbus_get_stats(NULL);
    printf("gateway scenario %u passed (requests=%lu, responses=%lu)\n", scenario,
           (unsigned long)s.requests, (unsigned long)s.responses);
    return 0;
}

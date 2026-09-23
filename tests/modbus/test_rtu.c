#include "modbus_rtu.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static size_t add_crc(uint8_t *data, size_t length)
{
    uint16_t crc = modbus_crc16(data, length);
    data[length++] = (uint8_t)crc;
    data[length++] = (uint8_t)(crc >> 8U);
    return length;
}

static void feed(modbus_rx_t *rx, const uint8_t *data, size_t length, uint32_t *now)
{
    size_t i;
    for(i = 0; i < length; ++i) {
        *now += rx->char_us;
        modbus_rx_feed(rx, data[i], 1U, 0U, *now);
    }
}

static void framing(void)
{
    modbus_rx_t rx;
    uint8_t data[257], out[256];
    uint32_t now = 0U;
    size_t i;
    for(i = 0; i < sizeof(data); ++i) { data[i] = (uint8_t)i; }
    modbus_rx_init(&rx, 115200U, 11U, now);
    assert(rx.t15_us == 750U && rx.t35_us == 1750U && rx.char_us == 96U);
    now += 2000U;
    modbus_rx_poll(&rx, now, 0U);
    feed(&rx, data, 256U, &now);
    modbus_rx_poll(&rx, now + 1749U, 0U);
    assert(modbus_rx_take(&rx, out) == 0U);
    modbus_rx_poll(&rx, now + 1750U, 0U);
    assert(modbus_rx_take(&rx, out) == 256U);
    assert(!memcmp(out, data, 256U));

    /* 超长、硬件错误、帧内非法间隔均应整帧丢弃，随后仍可接收。 */
    now += 2000U;
    feed(&rx, data, 257U, &now);
    modbus_rx_poll(&rx, now + 2000U, 0U);
    assert(modbus_rx_take(&rx, out) == 0U && rx.stats.overflows == 1U);
    now += 3000U;
    feed(&rx, data, 2U, &now);
    now += 1000U;
    feed(&rx, data, 2U, &now);
    modbus_rx_poll(&rx, now + 2000U, 0U);
    assert(modbus_rx_take(&rx, out) == 0U && rx.stats.timing_errors == 1U);
    now += 3000U;
    modbus_rx_feed(&rx, 0U, 0U, 1U, now);
    feed(&rx, data, 8U, &now);
    modbus_rx_poll(&rx, now + 2000U, 0U);
    assert(modbus_rx_take(&rx, out) == 0U && rx.stats.hardware_errors == 1U);

    /* 未及时取走旧帧时保留旧帧，丢弃新帧，绝不能拼接或覆盖。 */
    now += 3000U;
    feed(&rx, data, 8U, &now);
    now += 2000U;
    feed(&rx, data + 8U, 8U, &now);
    assert(modbus_rx_take(&rx, out) == 8U && !memcmp(out, data, 8U));
    modbus_rx_poll(&rx, now + 2000U, 0U);
    assert(modbus_rx_take(&rx, out) == 0U);

    /* 低波特率按字符时间计算；硬件仍在收字符时不能提前封帧。 */
    now = UINT32_MAX - 6000U;
    modbus_rx_init(&rx, 9600U, 11U, now);
    assert(rx.char_us == 1146U && rx.t15_us == 1719U && rx.t35_us == 4011U);
    now += 5000U;
    feed(&rx, data, 8U, &now);
    modbus_rx_poll(&rx, now + rx.t35_us, 1U);
    assert(modbus_rx_take(&rx, out) == 0U);
    modbus_rx_poll(&rx, now + rx.t35_us, 0U);
    assert(modbus_rx_take(&rx, out) == 8U);
}

static void protocol(void)
{
    uint8_t request[256] = {1, 3, 0, 0, 0, 10};
    uint8_t response[256] = {1, 3, 20};
    size_t n;
    assert(modbus_crc16(request, 6U) == 0xCDC5U);
    assert(modbus_crc_valid(request, add_crc(request, 6U)));
    assert(modbus_request_check(request, 8U) == 0U);
    n = add_crc(response, 23U);
    assert(modbus_response_matches(request, response, n));
    response[0] = 2U;
    add_crc(response, 23U);
    assert(!modbus_response_matches(request, response, n));
    modbus_exception(response, 1U, 3U, 2U);
    assert(modbus_response_matches(request, response, 5U));
    response[4] ^= 1U;
    assert(!modbus_response_matches(request, response, 5U));
    request[4] = request[5] = 0U;
    assert(modbus_request_check(request, 8U) == 3U);
    request[1] = 0x41U;
    assert(modbus_request_check(request, 8U) == 1U);
    add_crc(request, 6U);
    memcpy(response, request, 8U);
    assert(modbus_response_matches(request, response, 8U));
    response[1] = 0x42U;
    add_crc(response, 6U);
    assert(!modbus_response_matches(request, response, 8U));

    /* 各类功能码数量上限、字节数、写回显和地址范围检查。 */
    request[0] = 1U; request[1] = 1U; request[2] = request[3] = 0U;
    request[4] = 7U; request[5] = 0xD0U;
    assert(modbus_request_check(request, 8U) == 0U);
    request[5] = 0xD1U;
    assert(modbus_request_check(request, 8U) == 3U);
    request[1] = 4U; request[4] = 0U; request[5] = 125U;
    assert(modbus_request_check(request, 8U) == 0U);
    request[5] = 126U;
    assert(modbus_request_check(request, 8U) == 3U);
    request[1] = 5U; request[4] = 0xFFU; request[5] = 0U;
    assert(modbus_request_check(request, 8U) == 0U);
    request[5] = 1U;
    assert(modbus_request_check(request, 8U) == 3U);
    request[1] = 6U;
    add_crc(request, 6U);
    assert(modbus_response_matches(request, request, 8U));
    memcpy(response, request, 8U); response[3]++;
    add_crc(response, 6U);
    assert(!modbus_response_matches(request, response, 8U));
    request[1] = 15U; request[4] = 7U; request[5] = 0xB0U; request[6] = 246U;
    assert(modbus_request_check(request, 255U) == 0U);
    assert(modbus_request_check(request, 254U) == 3U);
    request[1] = 16U; request[4] = 0U; request[5] = 123U;
    assert(modbus_request_check(request, 255U) == 0U);
    request[5] = 124U;
    assert(modbus_request_check(request, 255U) == 3U);
    request[1] = 22U;
    assert(modbus_request_check(request, 10U) == 0U);
    request[1] = 23U; request[4] = 0U; request[5] = 125U;
    request[6] = request[7] = request[8] = 0U; request[9] = 121U; request[10] = 242U;
    assert(modbus_request_check(request, 255U) == 0U);
    request[9] = 122U;
    assert(modbus_request_check(request, 255U) == 3U);
    request[0] = 0U; request[1] = 3U;
    assert(modbus_request_check(request, 8U) == 3U);
    request[1] = 6U;
    assert(modbus_request_check(request, 8U) == 0U);
    request[0] = 1U; request[1] = 3U; request[2] = request[3] = 255U; request[5] = 2U;
    assert(modbus_request_check(request, 8U) == 3U);
}

int main(void)
{
    framing();
    protocol();
    puts("RTU framing and protocol tests passed");
    return 0;
}

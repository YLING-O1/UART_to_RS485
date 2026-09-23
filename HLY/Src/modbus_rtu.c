/**
 * @file modbus_rtu.c
 * @brief RTU 字符流分帧及报文结构检查。
 *
 * 分帧只决定一段字符流是否完整，CRC 和功能码检查由上层取帧后执行。
 * 该文件不加锁，调用者必须避免主循环与接收中断同时修改同一个接收对象。
 */
#include "modbus_rtu.h"
#include <string.h>

/* 结束当前活动帧：有效输入转为待取帧，失效输入只累计丢帧次数。
 * 保留 ready_length 对应的旧帧，不能因后续被丢弃的输入而清掉它。
 */
static void finish_frame(modbus_rx_t *rx)
{
    if(!rx->discard && rx->length != 0U) {
        rx->ready_length = rx->length;
        rx->ready_us = rx->last_us;
    } else if(rx->discard && rx->had_input) {
        ++rx->stats.dropped_frames;
    }
    rx->active = 0U;
    rx->length = 0U;
    rx->discard = 0U;
    rx->had_input = 0U;
}

/* 主动抛弃活动帧和待取帧，进入“等待静默”的同步状态。
 * had_input 清零，避免将这段人为同步等待误计为实际丢帧。
 */
void modbus_rx_reset(modbus_rx_t *rx, uint32_t now)
{
    rx->length = 0U;
    rx->ready_length = 0U;
    rx->last_us = now;
    rx->active = 1U;
    rx->discard = 1U;
    rx->had_input = 0U;
}

/* 按线路参数生成时序阈值，整型除法向上取整，避免得到偏短的等待时间。
 * 高于 19200 波特率使用固定阈值，低速按完整字符时长的 1.5/3.5 倍计算。
 */
void modbus_rx_init(modbus_rx_t *rx, uint32_t baudrate, uint8_t bits, uint32_t now)
{
    memset(rx, 0, sizeof(*rx));
    rx->char_us = ((uint32_t)bits * 1000000U + baudrate - 1U) / baudrate;
    rx->t15_us = baudrate > 19200U ? 750U :
                ((uint32_t)bits * 1500000U + baudrate - 1U) / baudrate;
    rx->t35_us = baudrate > 19200U ? 1750U :
                ((uint32_t)bits * 3500000U + baudrate - 1U) / baudrate;
    /* 初始化时等待总线静默，但不把启动同步计为错误帧。 */
    modbus_rx_reset(rx, now);
}

/* 输入一次接收事件。先判断上一帧是否结束，再决定新字节应保存还是丢弃。
 * discard 一旦置位便持续到完整帧间静默，不能从坏帧中间重新开始拼包。
 */
void modbus_rx_feed(modbus_rx_t *rx, uint8_t byte, uint8_t has_data,
                    uint32_t errors, uint32_t now)
{
    uint32_t delta = now - rx->last_us;
    /* 中断采样点位于字符接收完成时，比较静默长度需扣除当前字符时长。 */
    if(rx->active && delta >= rx->t35_us + rx->char_us) {
        /* 主循环尚未封帧，但新字节到达时间已证明前一帧结束。 */
        finish_frame(rx);
    } else if(rx->active && delta > rx->t15_us + rx->char_us && !rx->discard) {
        /* 间隔太长，不能视为同一帧；又未达到新帧要求，所以整帧失效。 */
        rx->discard = 1U;
        ++rx->stats.timing_errors;
    }
    if(!rx->active) {
        rx->active = 1U;
        rx->length = 0U;
        /* 仅有一个物理缓存；旧完整帧未取走时，新输入只能整帧丢弃。 */
        rx->discard = (rx->ready_length != 0U);
        if(rx->discard) {
            ++rx->stats.overflows;
        }
    }
    rx->last_us = now;
    rx->had_input = 1U;
    if(errors != 0U) {
        /* 校验、噪声、帧格式或溢出等硬件错误，均不能只跳过一个字节后继续拼帧。 */
        ++rx->stats.hardware_errors;
        rx->discard = 1U;
    }
    if(has_data && !rx->discard) {
        if(rx->length == sizeof(rx->data)) {
            rx->discard = 1U;
            ++rx->stats.overflows;
        } else {
            rx->data[rx->length++] = byte;
        }
    }
}

/* 没有后续字节时也要结束最后一帧，因此主循环需要周期调用此函数。
 * 正在接收的字符尚未产生字节完成回调，必须结合硬件活动状态避免提前封帧。
 */
void modbus_rx_poll(modbus_rx_t *rx, uint32_t now, uint8_t hardware_active)
{
    if(rx->active && !hardware_active && (uint32_t)(now - rx->last_us) >= rx->t35_us) {
        finish_frame(rx);
    }
}

/* 消费一次完整帧；只释放待取标志，不改变可能正在丢弃的后续输入状态。 */
size_t modbus_rx_take(modbus_rx_t *rx, uint8_t *data)
{
    size_t length = rx->ready_length;
    if(data != NULL && length != 0U) {
        memcpy(data, rx->data, length);
    }
    rx->ready_length = 0U;
    return length;
}

/* CRC 初始值为 0xFFFF，逐字节异或、逐位右移，反馈多项式为 0xA001。
 * 函数返回数值；CRC 在帧中的低字节先发顺序由组帧函数负责。
 */
uint16_t modbus_crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFFU;
    size_t i;
    unsigned bit;
    for(i = 0U; i < length; ++i) {
        crc ^= data[i];
        for(bit = 0U; bit < 8U; ++bit) {
            crc = (crc & 1U) ? (uint16_t)((crc >> 1U) ^ 0xA001U) : (uint16_t)(crc >> 1U);
        }
    }
    return crc;
}

/* 最短帧为地址、功能码和两字节 CRC。对包含 CRC 的整帧计算，正确时余数为零。 */
uint8_t modbus_crc_valid(const uint8_t *data, size_t length)
{
    return length >= 4U && length <= MODBUS_RTU_MAX_ADU && modbus_crc16(data, length) == 0U;
}

/* 异常帧布局：地址、原功能码置最高位、异常码、CRC 低字节、CRC 高字节。 */
size_t modbus_exception(uint8_t *data, uint8_t address, uint8_t function, uint8_t code)
{
    uint16_t crc;
    data[0] = address;
    data[1] = function | 0x80U;
    data[2] = code;
    crc = modbus_crc16(data, 3U);
    data[3] = (uint8_t)crc;
    data[4] = (uint8_t)(crc >> 8U);
    return 5U;
}

/* 将报文中的高字节在前的两字节字段转换为 16 位整数，不做指针对齐假设。 */
static uint16_t be16(const uint8_t *data)
{
    return (uint16_t)(((uint16_t)data[0] << 8U) | data[1]);
}

/* data 指向连续的“起始地址、数量”四字节字段。
 * 仅检查数量上限和 16 位地址空间边界，不假设从站实际实现了哪些寄存器。
 */
static uint8_t range_ok(const uint8_t *data, uint16_t maximum)
{
    uint32_t quantity = be16(data + 2U);
    return quantity != 0U && quantity <= maximum && (uint32_t)be16(data) + quantity <= 65536U;
}

/* 检查已通过 CRC 的请求结构：返回 0 表示通过，1 表示不支持功能，3 表示参数错误。
 * 以下 case 使用十进制常量：15/16/22/23 分别对应 0F/10/16/17 功能码。
 * 每个分支先检查长度，再访问字段，避免截断报文造成越界读取。
 */
uint8_t modbus_request_check(const uint8_t *data, size_t length)
{
    uint8_t fn;
    if(length < 4U || length > MODBUS_RTU_MAX_ADU) {
        return 3U;
    }
    fn = data[1];
    /* 广播仅允许已知写操作，读取广播直接由网关静默丢弃。 */
    if(data[0] == 0U && fn != 5U && fn != 6U && fn != 15U && fn != 16U && fn != 22U) {
        return 3U;
    }
    switch(fn) {
    case 1U: case 2U:
        /* 读线圈/离散输入：固定八字节请求，一次最多读取 2000 位。 */
        return length == 8U && range_ok(data + 2U, 2000U) ? 0U : 3U;
    case 3U: case 4U:
        /* 读保持/输入寄存器：固定八字节请求，一次最多读取 125 个寄存器。 */
        return length == 8U && range_ok(data + 2U, 125U) ? 0U : 3U;
    case 5U:
        /* 写单线圈只接受 0x0000（关闭）或 0xFF00（开启）。 */
        return length == 8U && (be16(data + 4U) == 0U || be16(data + 4U) == 0xFF00U) ? 0U : 3U;
    case 6U:
        /* 写单寄存器：值可以是任意 16 位数，因此这里只需检查帧长。 */
        return length == 8U ? 0U : 3U;
    case 15U:
        /* 写多线圈：数据字节数为位数除以八向上取整，帧长为字节数加九。 */
        return length >= 10U && range_ok(data + 2U, 1968U) &&
               data[6] == (be16(data + 4U) + 7U) / 8U && length == (size_t)data[6] + 9U ? 0U : 3U;
    case 16U:
        /* 写多寄存器：每个寄存器占两字节，最多 123 个；必须匹配字节数字段。 */
        return length >= 11U && range_ok(data + 2U, 123U) &&
               data[6] == be16(data + 4U) * 2U && length == (size_t)data[6] + 9U ? 0U : 3U;
    case 22U:
        /* 掩码写寄存器：地址、与掩码、或掩码各两字节，整个帧固定十字节。 */
        return length == 10U ? 0U : 3U;
    case 23U:
        /* 读写多寄存器：分别检查读范围、写范围，以及写数据的字节数。 */
        return length >= 15U && range_ok(data + 2U, 125U) && range_ok(data + 6U, 121U) &&
               data[10] == be16(data + 8U) * 2U && length == (size_t)data[10] + 13U ? 0U : 3U;
    default:
        return 1U;
    }
}

/* 判断收到的应答能否用于当前请求，不解释寄存器值本身。
 * 请求必须先通过结构校验；本函数自行验证应答 CRC 和必要的长度信息。
 * 不含事务编号的 RTU 无法仅凭这些字段排除所有极迟的同形应答。
 */
uint8_t modbus_response_matches(const uint8_t *request, const uint8_t *response,
                                size_t length)
{
    uint16_t bytes;
    if(!modbus_crc_valid(response, length) || response[0] != request[0]) {
        return 0U;
    }
    if(response[1] == (uint8_t)(request[1] | 0x80U)) {
        /* 合法的从站异常同样属于匹配应答，由网关原样返回上游。 */
        return length == 5U && response[2] != 0U;
    }
    if(response[1] != request[1]) {
        return 0U;
    }
    switch(request[1]) {
    case 1U: case 2U:
        /* 按请求的位数计算所需数据字节数，不能只核对地址和功能码。 */
        bytes = (uint16_t)((be16(request + 4U) + 7U) / 8U);
        return length == (size_t)bytes + 5U && response[2] == bytes;
    case 3U: case 4U: case 23U:
        /* 读类应答每个寄存器两字节；0x17 应答只包含读出的数据。 */
        bytes = (uint16_t)(be16(request + 4U) * 2U);
        return length == (size_t)bytes + 5U && response[2] == bytes;
    case 5U: case 6U: case 15U: case 16U:
        /* 前六字节应回显地址、功能码及写地址/写值或数量，CRC 已单独校验。 */
        return length == 8U && memcmp(request, response, 6U) == 0;
    case 22U:
        /* 掩码写应答回显包括两个掩码在内的前八字节。 */
        return length == 10U && memcmp(request, response, 8U) == 0;
    default:
        /* 对网关不认识的标准或厂商功能码，只核对地址、功能码、CRC 和基本帧长。
         * RTU 一次仅允许一笔在途事务，因此无需猜测厂商私有的数据结构。
         */
        return length >= 4U;
    }
}

/**
 * @file app_modbus.c
 * @brief 单主站、单笔在途事务的 Modbus RTU 网关状态机。
 *
 * 正常路径：接收 TTL 请求 -> 检查请求 -> RS485 整帧发送 ->
 * 等待匹配应答 -> TTL 整帧发送 -> 回到空闲。
 * 中断仅收集接收字节，主循环负责 CRC、协议判断和状态推进。
 * 所有协议时间戳均以微秒计，发送使用异步驱动，不在主循环忙等。
 */
#include "app_modbus.h"
#include "drv_rs485.h"
#include "systick.h"
#include <string.h>

#define APP_MODBUS_FORMAT_VALID(value) \
    ((value) == DRV_UART_8N1 || (value) == DRV_UART_8N2 || \
     (value) == DRV_UART_8E1 || (value) == DRV_UART_8O1)

_Static_assert(APP_MODBUS_TTL_BAUDRATE > 0U, "TTL 波特率必须大于零");
_Static_assert(APP_MODBUS_RS485_BAUDRATE > 0U, "RS485 波特率必须大于零");
_Static_assert(APP_MODBUS_FORMAT_VALID(APP_MODBUS_TTL_FORMAT), "TTL 串口格式无效");
_Static_assert(APP_MODBUS_FORMAT_VALID(APP_MODBUS_RS485_FORMAT), "RS485 串口格式无效");
_Static_assert(APP_MODBUS_ALLOW_UNKNOWN_UNICAST <= 1U, "未知功能码开关只能为 0 或 1");
_Static_assert(APP_MODBUS_RESPONSE_TIMEOUT_US > 0U && APP_MODBUS_RESPONSE_TIMEOUT_US < 0x80000000U,
               "应答超时必须位于无符号回绕安全范围内");
_Static_assert(APP_MODBUS_RECOVERY_US > 0U && APP_MODBUS_RECOVERY_US < 0x80000000U,
               "恢复时间必须位于无符号回绕安全范围内");
_Static_assert(APP_MODBUS_BROADCAST_DELAY_US < 0x80000000U && APP_MODBUS_BUS_WAIT_US > 0U &&
               APP_MODBUS_BUS_WAIT_US < 0x80000000U,
               "总线等待参数必须位于无符号回绕安全范围内");

/* 接收器由串口中断和主循环共用，主循环访问时须处于临界区。
 * request/response 为独立工作区，避免主循环检查报文时被新接收字节覆盖。
 */
static modbus_rx_t receivers[DRV_UART_PORT_COUNT];
static uint8_t request[MODBUS_RTU_MAX_ADU];  /* 本笔事务的请求，等待应答期间保持不变。 */
static uint8_t response[MODBUS_RTU_MAX_ADU]; /* 从站应答或网关自行生成的异常应答。 */
static size_t request_length, response_length; /* 有效帧长度，均包含地址和 CRC。 */
static volatile app_modbus_state_t phase;  /* 主循环更新，接收中断读取。 */
static volatile uint32_t fault_flags;      /* 锁存故障位，状态指示函数也会读取。 */
static app_modbus_stats_t counters;        /* 事务统计，忙时丢弃计数也会在中断中更新。 */
static modbus_rx_stats_t seen_rx[DRV_UART_PORT_COUNT]; /* 已处理过的接收错误快照。 */
static uint32_t phase_since, bus_tx_end, tx_limit; /* 状态起点、RS485 发送结束观察点、发送时限。 */
static uint8_t initialized, local_exception; /* 初始化标志、应答是否由网关自行生成。 */

/* 保存原中断屏蔽状态后进入临界区，返回值必须交给 __set_PRIMASK 恢复。
 * 不能简单地在退出时开启中断，否则会破坏外层临界区。
 */
static uint32_t lock_irq(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    return mask;
}

/* 判断时间间隔是否到期。无符号差值支持计数器回绕，但不能跨越完整计数周期。 */
static uint8_t expired(uint32_t now, uint32_t since, uint32_t interval)
{
    return (uint32_t)(now - since) >= interval;
}

/* 发送完成由主循环观察，短应答可能在 phase_since 更新前已经到达。
 * 有符号差值把这类“略早”的时间戳视为及时，同时超时上限被静态限制在 2^31 以内。
 */
static uint8_t response_byte_on_time(uint32_t timestamp)
{
    return (int32_t)(timestamp - phase_since) < (int32_t)APP_MODBUS_RESPONSE_TIMEOUT_US;
}

/* 返回一种串口格式从起始位到停止位的总位数。 */
static uint8_t format_bits(drv_uart_format_t format)
{
    return format == DRV_UART_8N1 ? 10U : 11U;
}

/* 串口中断回调：记录字符完成时间，将字节或纯错误事件交给对应分帧器。
 * 即使 has_data 为 0，硬件错误仍必须让当前帧失效。
 */
static void rx_event(drv_uart_port_t port, uint8_t byte, uint8_t has_data, uint32_t errors)
{
    modbus_rx_t *rx = &receivers[port];
    modbus_rx_feed(rx, byte, has_data, errors, systick_micros());
    /* 不缓存主站违规流水发送的请求，避免稍后执行已过期的写操作。 */
    if(port == DRV_UART_TTL && phase != APP_MODBUS_IDLE && !rx->discard) {
        rx->discard = 1U;
        ++counters.dropped_busy;
    }
}

/* 原子地取走一帧，返回包含 CRC 的长度；0 表示没有完整帧。
 * data 为 NULL 时仅丢弃该帧；ended 非空时返回最后一字节的接收时间。
 * 只有返回长度非零时，ended 的值才代表本次取出的帧。
 */
static size_t take_frame(drv_uart_port_t port, uint8_t *data, uint32_t *ended)
{
    size_t length;
    uint32_t mask = lock_irq();
    if(ended != NULL) {
        *ended = receivers[port].ready_us;
    }
    length = modbus_rx_take(&receivers[port], data);
    __set_PRIMASK(mask);
    return length;
}

/* 判断接收方向是否已静默 t3.5：硬件无正在接收的字符，软件无活动帧或待取帧。
 * 此检查本身不是总线仲裁；RS485 侧仍要求只有一个主站。
 */
static uint8_t quiet(drv_uart_port_t port)
{
    uint8_t result;
    uint32_t mask = lock_irq();
    uint32_t now = systick_micros();
    modbus_rx_t *rx = &receivers[port];
    result = !drv_uart_rx_active(port) && !rx->active && rx->ready_length == 0U &&
             expired(now, rx->last_us, rx->t35_us);
    __set_PRIMASK(mask);
    return result;
}

/* 处理两路接收静默超时，并将新出现的分帧错误转换为锁存告警。
 * 已处理过的旧统计不会重复触发告警，因此用户清除告警后可观察新的故障。
 */
static void service_rx(void)
{
    uint32_t mask = lock_irq();
    uint32_t now = systick_micros();
    unsigned p;
    /* 时间戳必须在锁内获取，避免与刚到达的字节相减产生错误的回绕判断。 */
    for(p = 0U; p < DRV_UART_PORT_COUNT; ++p) {
        modbus_rx_t *rx = &receivers[p];
        modbus_rx_poll(rx, now, drv_uart_rx_active((drv_uart_port_t)p));
        if(memcmp(&rx->stats, &seen_rx[p], sizeof(rx->stats)) != 0) {
            fault_flags |= APP_MODBUS_FAULT_RX;
            seen_rx[p] = rx->stats;
        }
    }
    __set_PRIMASK(mask);
}

/* 应答最后一个字节若在截止点前到达，还必须再等待 t3.5 才能确认帧结束。
 * 宽限只覆盖这段必要的静默时间；坏帧、截止点后到达的字节或持续占线都不会续期。
 */
static uint8_t response_pending_before_deadline(uint32_t now)
{
    uint8_t result;
    uint32_t mask = lock_irq();
    const modbus_rx_t *rx = &receivers[DRV_UART_RS485];
    uint32_t grace = APP_MODBUS_RESPONSE_TIMEOUT_US + rx->t35_us;
    result = rx->active && rx->had_input && !rx->discard &&
             response_byte_on_time(rx->last_us) &&
             grace >= APP_MODBUS_RESPONSE_TIMEOUT_US && !expired(now, phase_since, grace);
    __set_PRIMASK(mask);
    return result;
}

/* 切换事务状态，同时重置该状态的超时起点。 */
static void enter_phase(app_modbus_state_t next, uint32_t now)
{
    phase_since = now;
    phase = next;
}

/* 为当前请求准备异常应答；广播请求保持零长度，禁止应答。
 * recover 非零时先进入迟到帧隔离期，否则直接等待向 TTL 发送。
 * 该函数只构造报文和切换状态，不直接操作串口发送。
 */
static void make_exception(uint8_t code, uint32_t now, uint8_t recover)
{
    local_exception = 1U;
    if(request[0] != 0U) {
        response_length = modbus_exception(response, request[0], request[1], code);
        ++counters.gateway_exceptions;
    } else {
        response_length = 0U;
    }
    enter_phase(recover ? APP_MODBUS_RECOVERY : APP_MODBUS_SEND_RESPONSE, now);
}

/* 计算本批数据的物理发送时限，返回微秒数；与等待从站处理的超时不同。 */
static uint32_t wire_timeout(drv_uart_port_t port, size_t length)
{
    /* 随波特率和帧长度变化，另留 50 毫秒中断调度裕量。 */
    return (uint32_t)length * receivers[port].char_us + 50000U;
}

/* 当前不处于应答接收阶段时，清理从站主动上报或前一事务遗留的完整帧。 */
static void drop_unsolicited(void)
{
    if(take_frame(DRV_UART_RS485, NULL, NULL) != 0U) {
        ++counters.unexpected_responses;
    }
}

/* 一次性初始化两路串口、分帧器和接收回调。
 * 全程保护共享状态，成功后才置 initialized；失败时交由 main 停止启动。
 */
drv_uart_status_t app_modbus_init(void)
{
    drv_uart_status_t result;
    uint32_t mask = lock_irq();
    uint32_t now = systick_micros();
    if(initialized) {
        __set_PRIMASK(mask);
        return DRV_UART_BUSY;
    }
    result = drv_uart_init(DRV_UART_TTL, APP_MODBUS_TTL_BAUDRATE, NULL, NULL);
    if(result == DRV_UART_OK) {
        result = drv_rs485_init(APP_MODBUS_RS485_BAUDRATE);
    }
    if(result == DRV_UART_OK) {
        result = drv_uart_set_format(DRV_UART_TTL, APP_MODBUS_TTL_FORMAT);
    }
    if(result == DRV_UART_OK) {
        result = drv_uart_set_format(DRV_UART_RS485, APP_MODBUS_RS485_FORMAT);
    }
    if(result == DRV_UART_OK) {
        modbus_rx_init(&receivers[DRV_UART_TTL], APP_MODBUS_TTL_BAUDRATE,
                       format_bits(APP_MODBUS_TTL_FORMAT), now);
        modbus_rx_init(&receivers[DRV_UART_RS485], APP_MODBUS_RS485_BAUDRATE,
                       format_bits(APP_MODBUS_RS485_FORMAT), now);
        result = drv_uart_set_rx_hook(DRV_UART_TTL, rx_event);
        if(result == DRV_UART_OK) {
            result = drv_uart_set_rx_hook(DRV_UART_RS485, rx_event);
        }
    }
    if(result == DRV_UART_OK) {
        memset(&counters, 0, sizeof(counters));
        memset(seen_rx, 0, sizeof(seen_rx));
        request_length = response_length = 0U;
        fault_flags = 0U;
        bus_tx_end = now;
        enter_phase(APP_MODBUS_IDLE, now);
        initialized = 1U;
    }
    __set_PRIMASK(mask);
    return result;
}

/* 主循环调度入口：每次只推进当前状态，不循环等待串口或对端。
 * 驱动返回 OK 仅代表已接收发送任务，后续仍须检查 tx_busy。
 */
void app_modbus_poll(void)
{
    uint32_t now, ended, mask;
    size_t length;
    uint8_t exception;
    drv_uart_status_t status;
    if(!initialized) {
        return;
    }
    service_rx();
    now = systick_micros();
    /* 收到上一笔请求时可能已有另一完整帧等待处理；忙时也须清理这一情况。 */
    if(phase != APP_MODBUS_IDLE && take_frame(DRV_UART_TTL, NULL, NULL) != 0U) {
        mask = lock_irq();
        ++counters.dropped_busy;
        __set_PRIMASK(mask);
    }
    if(phase != APP_MODBUS_WAIT_RESPONSE && phase != APP_MODBUS_TX_REQUEST) {
        drop_unsolicited();
    }

    switch(phase) {
    case APP_MODBUS_IDLE:
        /* CRC 失败或地址不可用时静默丢弃，不能对损坏报文构造应答。
         * CRC 正确但功能码/参数不支持时，非广播请求可以返回协议异常。
         */
        request_length = take_frame(DRV_UART_TTL, request, NULL);
        if(request_length == 0U) {
            break;
        }
        if(!modbus_crc_valid(request, request_length)) {
            ++counters.crc_errors;
            fault_flags |= APP_MODBUS_FAULT_PROTOCOL;
            break;
        }
        if(request[0] > 247U || request[1] == 0U || request[1] >= 0x80U) {
            ++counters.invalid_requests;
            fault_flags |= APP_MODBUS_FAULT_PROTOCOL;
            break;
        }
        exception = modbus_request_check(request, request_length);
        /* 透明网关允许从站自行解释未知单播功能码；广播仍只允许已知写操作。 */
        if(exception == 1U && request[0] != 0U && APP_MODBUS_ALLOW_UNKNOWN_UNICAST != 0U) {
            exception = 0U;
        }
        if(exception != 0U) {
            ++counters.invalid_requests;
            fault_flags |= APP_MODBUS_FAULT_PROTOCOL;
            if(request[0] != 0U) {
                make_exception(exception, now, 0U);
            }
            break;
        }
        ++counters.requests;
        local_exception = 0U;
        response_length = 0U;
        enter_phase(APP_MODBUS_WAIT_BUS, now);
        break;

    case APP_MODBUS_WAIT_BUS:
        /* 请求保留在 request 中，等待不超过指定时限；路径不可用返回 0A。 */
        if(expired(now, phase_since, APP_MODBUS_BUS_WAIT_US)) {
            fault_flags |= APP_MODBUS_FAULT_TIMEOUT;
            make_exception(0x0AU, now, 1U);
            break;
        }
        /* 最后的空闲检查与拉高 DE 在同一临界区，避免已接收字节被忽略。 */
        mask = lock_irq();
        if(quiet(DRV_UART_RS485) && expired(now, bus_tx_end, receivers[DRV_UART_RS485].t35_us)) {
            status = drv_rs485_send(request, request_length);
            if(status == DRV_UART_OK) {
                tx_limit = wire_timeout(DRV_UART_RS485, request_length);
                enter_phase(APP_MODBUS_TX_REQUEST, now);
            } else if(status != DRV_UART_BUSY) {
                ++counters.driver_errors;
                fault_flags |= APP_MODBUS_FAULT_DRIVER;
                make_exception(0x0AU, now, 1U);
            }
        }
        __set_PRIMASK(mask);
        break;

    case APP_MODBUS_TX_REQUEST:
        /* tx_busy 在 TC 中断完成后才清零，此时最后一个停止位已发完。
         * 单播从此开始等待应答；广播仅等待处理时间，不等待应答。
         */
        if(!drv_rs485_tx_busy()) {
            bus_tx_end = now;
            if(request[0] == 0U) {
                ++counters.broadcasts;
                enter_phase(APP_MODBUS_BROADCAST_DELAY, now);
            } else {
                enter_phase(APP_MODBUS_WAIT_RESPONSE, now);
            }
        } else if(expired(now, phase_since, tx_limit)) {
            /* 可能已经发送了请求的一部分，不自动重新发送，以免重复执行写命令。 */
            (void)drv_rs485_abort_tx();
            ++counters.tx_timeouts;
            fault_flags |= APP_MODBUS_FAULT_TIMEOUT;
            bus_tx_end = now;
            make_exception(0x0AU, now, 1U);
        }
        break;

    case APP_MODBUS_WAIT_RESPONSE:
        /* 不匹配或损坏的应答不会重新开始计时，避免噪声无限延长当前事务。 */
        length = take_frame(DRV_UART_RS485, response, &ended);
        if(length != 0U) {
            /* 允许主循环稍晚取走已完整接收的及时应答，但不接受真正迟到的帧。
             * 发送结束观察之前已收到的快速应答，其时间差按有符号比较处理。
             */
            if(!modbus_crc_valid(response, length)) {
                ++counters.crc_errors;
                fault_flags |= APP_MODBUS_FAULT_PROTOCOL;
            } else if(response_byte_on_time(ended) &&
                      modbus_response_matches(request, response, length)) {
                response_length = length;
                enter_phase(APP_MODBUS_SEND_RESPONSE, now);
                break;
            } else {
                ++counters.unexpected_responses;
                fault_flags |= APP_MODBUS_FAULT_PROTOCOL;
            }
        }
        if(expired(now, phase_since, APP_MODBUS_RESPONSE_TIMEOUT_US) &&
           !response_pending_before_deadline(now)) {
            /* 0B 表示目标设备未能在时限内提供有效匹配应答。 */
            ++counters.response_timeouts;
            fault_flags |= APP_MODBUS_FAULT_TIMEOUT;
            make_exception(0x0BU, now, 1U);
        }
        break;

    case APP_MODBUS_BROADCAST_DELAY:
        /* 给全部从站留出广播处理时间；总线持续不安静时也不会无限停在此状态。 */
        if(expired(now, phase_since, APP_MODBUS_BROADCAST_DELAY_US) && quiet(DRV_UART_RS485)) {
            enter_phase(APP_MODBUS_IDLE, now);
        } else if(expired(now, phase_since, APP_MODBUS_BROADCAST_DELAY_US + APP_MODBUS_BUS_WAIT_US)) {
            fault_flags |= APP_MODBUS_FAULT_TIMEOUT;
            enter_phase(APP_MODBUS_IDLE, now);
        }
        break;

    case APP_MODBUS_RECOVERY:
        /* 接收错误会整帧丢弃，迟到应答在恢复期间持续清理，不用于下一笔请求。 */
        if(expired(now, phase_since, APP_MODBUS_RECOVERY_US)) {
            mask = lock_irq();
            modbus_rx_reset(&receivers[DRV_UART_RS485], systick_micros());
            __set_PRIMASK(mask);
            enter_phase(APP_MODBUS_SEND_RESPONSE, now);
        }
        break;

    case APP_MODBUS_SEND_RESPONSE:
        /* 广播故障恢复后也会经过这里，零长度分支确保绝不对广播回包。
         * TTL 忙时保留 response，直到驱动接受或等待超时。
         */
        if(response_length == 0U) {
            enter_phase(APP_MODBUS_IDLE, now);
            break;
        }
        if(expired(now, phase_since, APP_MODBUS_BUS_WAIT_US)) {
            (void)drv_uart_abort_tx(DRV_UART_TTL);
            ++counters.driver_errors;
            fault_flags |= APP_MODBUS_FAULT_DRIVER;
            enter_phase(APP_MODBUS_IDLE, now);
            break;
        }
        if(!quiet(DRV_UART_TTL)) {
            break;
        }
        status = drv_uart_send(DRV_UART_TTL, response, response_length);
        if(status == DRV_UART_OK) {
            if(!local_exception) {
                ++counters.responses;
            }
            tx_limit = wire_timeout(DRV_UART_TTL, response_length);
            enter_phase(APP_MODBUS_TX_RESPONSE, now);
        } else if(status != DRV_UART_BUSY) {
            ++counters.driver_errors;
            fault_flags |= APP_MODBUS_FAULT_DRIVER;
            enter_phase(APP_MODBUS_IDLE, now);
        }
        break;

    case APP_MODBUS_TX_RESPONSE:
        /* TTL 应答发送完成才开放下一笔事务；发送卡住时中止并记录告警。 */
        if(!drv_uart_tx_busy(DRV_UART_TTL)) {
            enter_phase(APP_MODBUS_IDLE, now);
        } else if(expired(now, phase_since, tx_limit)) {
            (void)drv_uart_abort_tx(DRV_UART_TTL);
            ++counters.tx_timeouts;
            fault_flags |= APP_MODBUS_FAULT_TIMEOUT;
            enter_phase(APP_MODBUS_IDLE, now);
        }
        break;
    default:
        break;
    }
}

/* 在临界区内复制一致的快照，防止串口中断同时更新计数和分帧状态。 */
void app_modbus_get_stats(app_modbus_stats_t *stats)
{
    uint32_t mask;
    if(stats == NULL) {
        return;
    }
    mask = lock_irq();
    *stats = counters;
    stats->faults = fault_flags;
    stats->state = phase;
    stats->ttl_rx = receivers[DRV_UART_TTL].stats;
    stats->rs485_rx = receivers[DRV_UART_RS485].stats;
    __set_PRIMASK(mask);
}

/* 轻量读取故障位，可用于 SysTick 中的 LED 状态显示。 */
uint32_t app_modbus_faults(void) { return fault_flags; }
/* 仅解除锁存告警，不清累计统计，也不干预正在进行的事务。 */
void app_modbus_clear_faults(void)
{
    uint32_t mask = lock_irq();
    fault_flags = 0U;
    __set_PRIMASK(mask);
}

/* 清零累计统计但不改变状态机、帧缓存和锁存故障，适合在线建立新的观测基线。 */
void app_modbus_clear_stats(void)
{
    uint32_t mask = lock_irq();
    memset(&counters, 0, sizeof(counters));
    memset(&receivers[DRV_UART_TTL].stats, 0, sizeof(receivers[DRV_UART_TTL].stats));
    memset(&receivers[DRV_UART_RS485].stats, 0, sizeof(receivers[DRV_UART_RS485].stats));
    memset(seen_rx, 0, sizeof(seen_rx));
    __set_PRIMASK(mask);
}

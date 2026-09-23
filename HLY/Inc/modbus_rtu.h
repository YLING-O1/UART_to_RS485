/**
 * @file modbus_rtu.h
 * @brief 不依赖芯片寄存器的 RTU 分帧、CRC 和报文检查接口。
 *
 * 本模块只处理协议数据，不初始化串口、不控制 RS485 方向，也不决定重试策略。
 * 时间参数统一使用微秒；对象内的接收缓存由调用者负责并发访问保护。
 */
#ifndef UART_TO_RS485_MODBUS_RTU_H
#define UART_TO_RS485_MODBUS_RTU_H

#include <stdint.h>
#include <stddef.h>

#define MODBUS_RTU_MAX_ADU 256U /* 整个 RTU 帧上限，包含地址、功能码、数据和两字节 CRC。 */

typedef struct {
    uint32_t timing_errors;   /* 帧内静默超出允许范围而使帧失效的次数。 */
    uint32_t hardware_errors; /* 接收到的硬件错误事件数，不是错误位的个数。 */
    uint32_t overflows;       /* 帧超过长度上限，或完整帧槽位尚未释放的次数。 */
    uint32_t dropped_frames;  /* 分帧结束时确认丢弃的有输入帧数，不含启动同步等待。 */
} modbus_rx_stats_t;

/* 一个完整帧槽位；上层必须及时取走，禁止覆盖尚未处理的完整帧。 */
typedef struct {
    uint8_t data[MODBUS_RTU_MAX_ADU]; /* 正在接收或等待上层取走的帧，二者复用存储区。 */
    size_t length;        /* 当前活动帧已保存的字节数。 */
    size_t ready_length;  /* 待取完整帧长度；非零期间不能覆盖 data。 */
    uint32_t last_us;     /* 最近接收事件或重置同步起点的微秒时间。 */
    uint32_t ready_us;    /* 待取完整帧最后一字节的时间，不是上层读取时间。 */
    uint32_t char_us;     /* 一个串口字符的总传输时间，向上取整为微秒。 */
    uint32_t t15_us;      /* 帧内允许静默间隔的判断阈值。 */
    uint32_t t35_us;      /* 判定帧结束及重新同步所需的静默间隔。 */
    uint8_t active;       /* 正在处理输入帧，或等待重置后的同步静默。 */
    uint8_t discard;      /* 当前活动帧已失效，直到完整静默前不再保存字节。 */
    uint8_t had_input;    /* 活动期间确实收到过字节/错误事件，用于排除空同步统计。 */
    modbus_rx_stats_t stats; /* 此接收器自己的累计统计。 */
} modbus_rx_t;

/* 这些函数不自行加锁；接收中断与主循环共用对象时，由调用者提供临界区。 */
/* 初始化并清零统计；baudrate 必须非零，bits 是起始位至停止位的总位数。
 * 8N1 使用 10 位，8N2/8E1/8O1 使用 11 位；now 是当前微秒时间。
 */
void modbus_rx_init(modbus_rx_t *rx, uint32_t baudrate, uint8_t bits, uint32_t now);
/* 每次串口接收事件调用：has_data 指示 byte 是否有效，errors 非零表示硬件错误。
 * 即使没有可读字节，也应上报错误；这里不做 CRC 检查，仅收集和划分帧。
 */
void modbus_rx_feed(modbus_rx_t *rx, uint8_t byte, uint8_t has_data,
                    uint32_t errors, uint32_t now);
/* 主循环检查静默超时；hardware_active 非零时不能封帧，防止截断尚未收完的字符。 */
void modbus_rx_poll(modbus_rx_t *rx, uint32_t now, uint8_t hardware_active);
/* 取走待处理帧并释放槽位，返回实际长度；无完整帧返回 0。
 * data 非空时必须至少可容纳 MODBUS_RTU_MAX_ADU 字节，为 NULL 时仅丢弃。
 * 返回非零不等于帧内容合法，上层仍须检查 CRC 和请求/应答格式。
 */
size_t modbus_rx_take(modbus_rx_t *rx, uint8_t *data);
/* 丢弃待处理数据，并重新等待完整静默间隔；保留错误统计。 */
void modbus_rx_reset(modbus_rx_t *rx, uint32_t now);

/* 计算指定字节序列的 CRC16 数值；组帧时应先发送低字节，再发送高字节。 */
uint16_t modbus_crc16(const uint8_t *data, size_t length);
/* length 包含末尾 CRC，检查帧长范围及整个帧的 CRC 余数是否为零。 */
uint8_t modbus_crc_valid(const uint8_t *data, size_t length);
/* 生成五字节异常帧，data 至少可写五字节；function 传入原始请求功能码。
 * 是否允许对该地址应答由调用者判断，本函数本身不排除广播地址。
 */
size_t modbus_exception(uint8_t *data, uint8_t address, uint8_t function, uint8_t code);
/* 返回 0 表示请求合法，其他值为应返回的异常码；CRC 由调用者先行校验。 */
uint8_t modbus_request_check(const uint8_t *data, size_t length);
/* 校验地址、功能码、响应结构、字节数或写入回显；包含 CRC 校验。
 * 已知功能码执行严格检查；未知功能码执行地址、功能码、CRC 和基本长度检查。
 * length 是应答长度。返回 1 表示匹配，包括非零异常码应答。
 */
uint8_t modbus_response_matches(const uint8_t *request, const uint8_t *response,
                                size_t length);

#endif

/**
 * @file app_modbus.h
 * @brief TTL 与 RS485 之间的 Modbus RTU 转发网关接口。
 *
 * 本模块负责请求调度和异常恢复；modbus_rtu 负责帧格式及 CRC；
 * drv_uart / drv_rs485 负责硬件收发。网关本身不提供从站寄存器表。
 */
#ifndef UART_TO_RS485_APP_MODBUS_H
#define UART_TO_RS485_APP_MODBUS_H

#include "drv_uart.h"
#include "modbus_rtu.h"

/* 串口参数集中配置。无校验的标准 RTU 使用两个停止位；有校验时使用一个停止位。
 * TTL 与 RS485 可以使用不同波特率和格式，网关会分别计算两侧的字符时间。
 * 这些宏允许通过编译选项覆盖，方便针对实际主站和从站直接生成固件。
 */
#ifndef APP_MODBUS_TTL_BAUDRATE
#define APP_MODBUS_TTL_BAUDRATE         115200U
#endif
#ifndef APP_MODBUS_RS485_BAUDRATE
#define APP_MODBUS_RS485_BAUDRATE       115200U
#endif
#ifndef APP_MODBUS_TTL_FORMAT
#define APP_MODBUS_TTL_FORMAT           DRV_UART_8N2
#endif
#ifndef APP_MODBUS_RS485_FORMAT
#define APP_MODBUS_RS485_FORMAT         DRV_UART_8N2
#endif

/* 为 1 时，结构未知但地址、功能码和 CRC 合法的单播帧仍按透明网关转发。
 * 已知功能码继续执行严格的长度、数量和应答结构检查；未知广播始终拒绝。
 */
#ifndef APP_MODBUS_ALLOW_UNKNOWN_UNICAST
#define APP_MODBUS_ALLOW_UNKNOWN_UNICAST 1U
#endif

#ifndef APP_MODBUS_RESPONSE_TIMEOUT_US
#define APP_MODBUS_RESPONSE_TIMEOUT_US  500000U  /* 请求发送完成后，最后一个应答字节的到达时限。 */
#endif
#ifndef APP_MODBUS_RECOVERY_US
#define APP_MODBUS_RECOVERY_US          500000U  /* 故障后隔离迟到应答的时间。 */
#endif
#ifndef APP_MODBUS_BROADCAST_DELAY_US
#define APP_MODBUS_BROADCAST_DELAY_US   100000U  /* 广播发送完成后，留给从站处理的时间。 */
#endif
#ifndef APP_MODBUS_BUS_WAIT_US
#define APP_MODBUS_BUS_WAIT_US          100000U  /* 等待下游或上游具备发送条件的时限。 */
#endif

/* 单笔事务状态：正常单播从空闲进入下游发送，收到应答后再发送至上游。 */
typedef enum {
    APP_MODBUS_IDLE = 0,         /* 等待并校验 TTL 主站请求。 */
    APP_MODBUS_WAIT_BUS,         /* 等待 RS485 静默，再提交整个请求帧。 */
    APP_MODBUS_TX_REQUEST,       /* 请求已提交，等待最后一个停止位发送完成。 */
    APP_MODBUS_WAIT_RESPONSE,    /* 等待地址、功能码和内容结构匹配的从站应答。 */
    APP_MODBUS_BROADCAST_DELAY,  /* 广播不收应答，仅等待从站完成处理。 */
    APP_MODBUS_RECOVERY,         /* 故障后的隔离期，丢弃迟到数据。 */
    APP_MODBUS_SEND_RESPONSE,    /* 应答已准备好，等待向 TTL 提交发送。 */
    APP_MODBUS_TX_RESPONSE       /* 等待 TTL 应答物理发送完成，再接受下一笔请求。 */
} app_modbus_state_t;

/* 故障位可以按位或组合；告警锁存不代表状态机停止运行。 */
enum {
    APP_MODBUS_FAULT_RX = 1U,       /* 接收时序、硬件错误、缓冲溢出或丢帧。 */
    APP_MODBUS_FAULT_PROTOCOL = 2U, /* CRC、请求格式或应答匹配检查失败。 */
    APP_MODBUS_FAULT_TIMEOUT = 4U,  /* 总线等待、发送或从站应答超时。 */
    APP_MODBUS_FAULT_DRIVER = 8U    /* 驱动请求失败或上游发送条件等待失败。 */
};

/* 统计用于诊断，计数器为累计值，溢出后自然回绕。 */
typedef struct {
    uint32_t requests;        /* 通过请求检查并进入转发流程的数量，包含广播。 */
    uint32_t responses;       /* 已提交给 TTL 驱动的正常或从站异常应答数。 */
    uint32_t broadcasts;      /* 已观察到发送完成的广播数量，不代表从站执行成功。 */
    uint32_t crc_errors;      /* 上下游完整帧的 CRC/基本帧长检查失败次数。 */
    uint32_t invalid_requests; /* 地址、功能码或请求内容不合法的次数。 */
    uint32_t unexpected_responses; /* 不匹配、迟到或当前不应接收的应答数量。 */
    uint32_t dropped_busy;    /* 正忙于上一笔事务而丢弃新请求的次数。 */
    uint32_t response_timeouts; /* 等待从站完整应答超时的次数。 */
    uint32_t tx_timeouts;     /* TTL 或 RS485 发送卡住而中止的次数。 */
    uint32_t driver_errors;   /* 驱动提交失败等事件，不包含正常的暂时 BUSY。 */
    uint32_t gateway_exceptions; /* 网关生成的非广播异常帧数，不代表已成功发出。 */
    uint32_t faults;          /* 当前锁存的 APP_MODBUS_FAULT_* 位掩码。 */
    app_modbus_state_t state; /* 获取快照时的事务状态。 */
    modbus_rx_stats_t ttl_rx; /* TTL 侧分帧器的累计统计。 */
    modbus_rx_stats_t rs485_rx; /* RS485 侧分帧器的累计统计。 */
} app_modbus_stats_t;

/* GPIO、时钟和 SysTick 初始化后调用；本函数初始化并独占两路串口。
 * 上游 TTL 必须为唯一主站，一次仅发一个请求，收到应答后才能发下一笔。
 * 对 01/02/03/04/05/06/0F/10/16/17 执行严格结构检查；默认透明转发其他合法单播功能码。
 * 地址 0 仅转发合法广播写，绝不应答；1～247 原地址转发，无寄存器映射。
 * 不重试已发送请求（包括读取），避免迟到应答串单及写操作重复执行。
 * 超时恢复期间丢弃迟到帧，恢复结束后才向上游报告异常 0A/0B。
 * RTU 无事务编号，超过恢复窗口的同地址同功能迟到应答仍无法绝对区分。
 * 返回 DRV_UART_OK 表示初始化成功；重复调用返回 DRV_UART_BUSY。
 * 其他错误由驱动返回，调用者应停止后续启动流程。
 */
drv_uart_status_t app_modbus_init(void);
/* 主循环至少每毫秒调用一次；不允许与 app_bridge 或其他串口业务同时运行。 */
void app_modbus_poll(void);
/* 复制当前统计快照，函数内部保护共享数据；stats 为 NULL 时直接返回。
 * 建议从主循环调用，不要在串口接收回调中调用。
 */
void app_modbus_get_stats(app_modbus_stats_t *stats);
/* 故障位锁存用于 LED 告警；清除告警不清统计，不会重新执行请求。 */
uint32_t app_modbus_faults(void);
void app_modbus_clear_faults(void);
/* 清零累计事务和接收统计，但保留当前故障位和正在进行的事务。 */
void app_modbus_clear_stats(void);

#endif

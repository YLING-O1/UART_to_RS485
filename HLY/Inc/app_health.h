/**
 * @file app_health.h
 * @brief 运行状态快照、调试器命令和异常复位接口。
 *
 * g_app_health 是稳定的调试入口，不占用串口或 Modbus 地址。连接 SWD 后可直接
 * 查看启动状态、复位来源和网关统计，也可向 command 写入命令枚举值。
 */
#ifndef UART_TO_RS485_APP_HEALTH_H
#define UART_TO_RS485_APP_HEALTH_H

#include "app_modbus.h"
#include <stdint.h>

#define APP_HEALTH_MAGIC       0x484C5448UL /* ASCII：HLTH。 */
#define APP_HEALTH_VERSION     1U

typedef enum {
    APP_HEALTH_STARTUP_BOOTING = 0, /* 尚在初始化。 */
    APP_HEALTH_STARTUP_RUNNING,     /* 网关和看门狗均已启动。 */
    APP_HEALTH_STARTUP_CLOCK_ERROR, /* 系统时钟初始化失败。 */
    APP_HEALTH_STARTUP_MODBUS_ERROR,/* 串口或 Modbus 网关初始化失败。 */
    APP_HEALTH_STARTUP_WATCHDOG_ERROR /* 独立看门狗配置失败。 */
} app_health_startup_t;

typedef enum {
    APP_HEALTH_FAULT_NONE = 0,
    APP_HEALTH_FAULT_NMI,
    APP_HEALTH_FAULT_SRAM_PARITY,
    APP_HEALTH_FAULT_HARDFAULT,
    APP_HEALTH_FAULT_SVC,
    APP_HEALTH_FAULT_PENDSV
} app_health_fault_t;

typedef enum {
    APP_HEALTH_COMMAND_NONE = 0,
    APP_HEALTH_COMMAND_CLEAR_FAULTS = 1,
    APP_HEALTH_COMMAND_CLEAR_STATS = 2,
    APP_HEALTH_COMMAND_CLEAR_ALL = 3
} app_health_command_t;

typedef enum {
    APP_HEALTH_COMMAND_RESULT_NONE = 0,
    APP_HEALTH_COMMAND_RESULT_OK,
    APP_HEALTH_COMMAND_RESULT_INVALID
} app_health_command_result_t;

/* 字段仅使用固定宽度整数，便于不同调试器稳定读取。
 * command 是唯一允许外部写入的字段，其余字段均由固件维护。
 */
typedef struct {
    uint32_t magic;          /* 固定为 APP_HEALTH_MAGIC，用于识别结构。 */
    uint16_t version;        /* 结构版本。 */
    uint16_t size;           /* 当前结构总字节数。 */
    uint32_t reset_flags;    /* 启动时读取到的 RCU_RSTSCK 复位标志。 */
    uint32_t last_fault;     /* 上一次异常复位前记录的 APP_HEALTH_FAULT_*。 */
    uint32_t startup_status; /* APP_HEALTH_STARTUP_*。 */
    uint32_t uptime_ms;      /* 最近一次主循环心跳的毫秒时间。 */
    uint32_t loop_count;     /* 主循环已完成的次数，自然回绕。 */
    uint32_t command;        /* 调试器写入 APP_HEALTH_COMMAND_*，处理后自动清零。 */
    uint32_t command_result; /* 最近一条命令的处理结果。 */
    app_modbus_stats_t modbus; /* 每 100 毫秒或执行命令后更新的网关快照。 */
} app_health_t;

extern volatile app_health_t g_app_health;

/* 应在 main 最开始调用，读取并清除硬件复位标志，恢复上次异常原因。 */
void app_health_init(void);
/* 更新启动阶段，错误停机前也应调用。 */
void app_health_set_startup(app_health_startup_t status);
/* 主循环调用，处理调试命令并更新公开快照。 */
void app_health_poll(uint32_t now_ms);
/* 异常处理函数调用：在不初始化 RAM 的区域记录原因，然后触发系统复位。 */
void app_health_fault_reset(app_health_fault_t reason) __attribute__((noreturn));

#endif

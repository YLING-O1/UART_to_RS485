/**
 * @file app_health.c
 * @brief 无通信侵入的运行诊断与异常复位实现。
 */
#include "app_health.h"
#include "gd32e23x.h"
#include <string.h>

#define APP_HEALTH_RETAINED_MAGIC 0x4641554CUL /* ASCII：FAUL。 */
#define APP_HEALTH_SNAPSHOT_MS    100U

typedef struct {
    uint32_t magic;
    uint32_t magic_inverse;
    uint32_t reason;
    uint32_t reason_inverse;
} app_health_retained_fault_t;

/* .noinit 不会在复位启动时被清零；双重反码用于排除上电后的随机 RAM 内容。 */
static volatile app_health_retained_fault_t retained_fault
    __attribute__((section(".noinit"), used));

volatile app_health_t g_app_health;
static uint32_t last_snapshot_ms;
static uint32_t loop_count;
static uint8_t snapshot_pending;

/* 将 Modbus 统计复制到公开结构；读取过程由 app_modbus 自行保护。 */
static void update_snapshot(void)
{
    app_modbus_stats_t snapshot;
    app_modbus_get_stats(&snapshot);
    g_app_health.modbus = snapshot;
}

void app_health_init(void)
{
    app_health_t initial;
    uint32_t reset_mask = RCU_RSTSCK_V12RSTF | RCU_RSTSCK_OBLRSTF |
                          RCU_RSTSCK_EPRSTF | RCU_RSTSCK_PORRSTF |
                          RCU_RSTSCK_SWRSTF | RCU_RSTSCK_FWDGTRSTF |
                          RCU_RSTSCK_WWDGTRSTF | RCU_RSTSCK_LPRSTF;
    memset(&initial, 0, sizeof(initial));
    initial.magic = APP_HEALTH_MAGIC;
    initial.version = APP_HEALTH_VERSION;
    initial.size = (uint16_t)sizeof(initial);
    initial.reset_flags = RCU_RSTSCK & reset_mask;
    initial.startup_status = APP_HEALTH_STARTUP_BOOTING;
    if(retained_fault.magic == APP_HEALTH_RETAINED_MAGIC &&
       retained_fault.magic_inverse == ~APP_HEALTH_RETAINED_MAGIC &&
       retained_fault.reason_inverse == ~retained_fault.reason) {
        initial.last_fault = retained_fault.reason;
    }
    /* 先使旧记录失效，下一次异常仅在最后写入 magic 后才成为有效记录。 */
    retained_fault.magic = 0U;
    retained_fault.magic_inverse = 0U;
    retained_fault.reason = 0U;
    retained_fault.reason_inverse = 0U;
    g_app_health = initial;
    last_snapshot_ms = 0U;
    loop_count = 0U;
    snapshot_pending = 1U;
    rcu_all_reset_flag_clear();
}

void app_health_set_startup(app_health_startup_t status)
{
    g_app_health.startup_status = (uint32_t)status;
}

void app_health_poll(uint32_t now_ms)
{
    uint32_t command;
    ++loop_count;
    g_app_health.loop_count = loop_count;
    g_app_health.uptime_ms = now_ms;

    command = g_app_health.command;
    if(command != APP_HEALTH_COMMAND_NONE) {
        switch(command) {
        case APP_HEALTH_COMMAND_CLEAR_FAULTS:
            app_modbus_clear_faults();
            g_app_health.command_result = APP_HEALTH_COMMAND_RESULT_OK;
            break;
        case APP_HEALTH_COMMAND_CLEAR_STATS:
            app_modbus_clear_stats();
            g_app_health.command_result = APP_HEALTH_COMMAND_RESULT_OK;
            break;
        case APP_HEALTH_COMMAND_CLEAR_ALL:
            app_modbus_clear_faults();
            app_modbus_clear_stats();
            g_app_health.command_result = APP_HEALTH_COMMAND_RESULT_OK;
            break;
        default:
            g_app_health.command_result = APP_HEALTH_COMMAND_RESULT_INVALID;
            break;
        }
        g_app_health.command = APP_HEALTH_COMMAND_NONE;
        snapshot_pending = 1U;
    }

    if(snapshot_pending || (uint32_t)(now_ms - last_snapshot_ms) >= APP_HEALTH_SNAPSHOT_MS) {
        update_snapshot();
        last_snapshot_ms = now_ms;
        snapshot_pending = 0U;
    }
}

void app_health_fault_reset(app_health_fault_t reason)
{
    __disable_irq();
    retained_fault.reason = (uint32_t)reason;
    retained_fault.reason_inverse = ~(uint32_t)reason;
    retained_fault.magic_inverse = ~APP_HEALTH_RETAINED_MAGIC;
    retained_fault.magic = APP_HEALTH_RETAINED_MAGIC;
    __DSB();
    NVIC_SystemReset();
    while(1) {
        __NOP();
    }
}

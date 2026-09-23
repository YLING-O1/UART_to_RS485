/**
 * @file drv_watchdog.c
 * @brief 使用 IRC40K 的独立看门狗实现。
 */
#include "drv_watchdog.h"
#include "systick.h"

#define DRV_WATCHDOG_IRC40K_HZ  40000U
#define DRV_WATCHDOG_DIVIDER    256U
#define DRV_WATCHDOG_RELOAD \
    (((DRV_WATCHDOG_IRC40K_HZ * DRV_WATCHDOG_TIMEOUT_MS + \
       DRV_WATCHDOG_DIVIDER * 1000U - 1U) / \
      (DRV_WATCHDOG_DIVIDER * 1000U)) - 1U)

_Static_assert(DRV_WATCHDOG_TIMEOUT_MS > 0U, "看门狗时间必须大于零");
_Static_assert(DRV_WATCHDOG_RELOAD <= 0x0FFFU, "看门狗时间超过硬件范围");

static uint8_t watchdog_started;
static uint32_t last_feed_ms;

ErrStatus drv_watchdog_init(void)
{
    ErrStatus result;
    if(watchdog_started) {
        return SUCCESS;
    }
    /* 单步调试暂停内核时冻结计数器，避免断点造成非预期复位。 */
    dbg_periph_enable(DBG_FWDGT_HOLD);
    result = fwdgt_config((uint16_t)DRV_WATCHDOG_RELOAD, FWDGT_PSC_DIV256);
    if(result == SUCCESS) {
        last_feed_ms = systick_millis();
        watchdog_started = 1U;
    }
    return result;
}

void drv_watchdog_kick(void)
{
    if(watchdog_started) {
        uint32_t now_ms = systick_millis();
        uint32_t elapsed = now_ms - last_feed_ms;
        /* 主循环存活且 SysTick 前进才允许喂狗。串口中断反复唤醒主循环，
         * 也不能掩盖毫秒节拍停摆；无流量的正常空闲仍能喂狗。
         * 无符号差值支持毫秒回绕，并拒绝明显倒退的时间戳。
         */
        if(elapsed >= DRV_WATCHDOG_FEED_INTERVAL_MS && elapsed < 0x80000000U) {
            fwdgt_counter_reload();
            last_feed_ms = now_ms;
        }
    }
}

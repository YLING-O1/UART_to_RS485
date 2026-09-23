/* 使用真实看门狗驱动，模拟独立毫秒节拍及硬件刷新入口。 */
#include "drv_watchdog.h"
#include "systick.h"
#include <assert.h>
#include <stdio.h>

uint32_t mock_mask;
static uint32_t now_ms = UINT32_MAX - 5U;
static unsigned reloads, configurations, debug_holds;
static ErrStatus config_result = ERROR;

uint32_t systick_millis(void) { return now_ms; }
void dbg_periph_enable(uint32_t peripheral)
{
    assert(peripheral == DBG_FWDGT_HOLD);
    ++debug_holds;
}
ErrStatus fwdgt_config(uint16_t reload, uint8_t divider)
{
    assert(reload == 312U && divider == FWDGT_PSC_DIV256);
    ++configurations;
    return config_result;
}
void fwdgt_counter_reload(void) { ++reloads; }

int main(void)
{
    drv_watchdog_kick();
    assert(reloads == 0U);
    assert(drv_watchdog_init() == ERROR);
    drv_watchdog_kick();
    assert(reloads == 0U);

    config_result = SUCCESS;
    assert(drv_watchdog_init() == SUCCESS);
    assert(drv_watchdog_init() == SUCCESS);
    assert(configurations == 2U && debug_holds == 2U);
    /* 冻结节拍时反复执行主循环不能喂狗。 */
    for(unsigned i = 0U; i < 10000U; ++i) { drv_watchdog_kick(); }
    assert(reloads == 0U);
    now_ms += DRV_WATCHDOG_FEED_INTERVAL_MS - 1U;
    drv_watchdog_kick();
    assert(reloads == 0U);
    ++now_ms; /* 验证跨越 UINT32_MAX 后仍可刷新。 */
    drv_watchdog_kick();
    assert(reloads == 1U);
    for(unsigned i = 0U; i < 10000U; ++i) { drv_watchdog_kick(); }
    assert(reloads == 1U);
    --now_ms;
    drv_watchdog_kick();
    assert(reloads == 1U);
    now_ms += DRV_WATCHDOG_FEED_INTERVAL_MS + 1U;
    drv_watchdog_kick();
    assert(reloads == 2U);
    /* 不模拟任何串口输入，正常空闲仍按节拍喂狗。 */
    for(unsigned i = 0U; i < 300U; ++i) {
        now_ms += DRV_WATCHDOG_FEED_INTERVAL_MS;
        drv_watchdog_kick();
    }
    assert(reloads == 302U);
    puts("Watchdog heartbeat tests passed");
    return 0;
}

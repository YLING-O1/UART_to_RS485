#include "gd32e23x.h"
#include "systick.h"
#include <assert.h>
#include <stdio.h>

uint32_t mock_mask, SystemCoreClock = 72000000U;
mock_systick_t mock_systick;
mock_scb_t mock_scb;

int main(void)
{
    systick_config();
    assert(SysTick->LOAD == 71999U);
    assert(systick_millis() == 0U && systick_micros() == 0U);
    SysTick->VAL = SysTick->LOAD - 720U;
    assert(systick_micros() == 10U && mock_mask == 0U);
    mock_mask = 1U;
    assert(systick_micros() == 10U && mock_mask == 1U);
    mock_mask = 0U;
    /* 已重装但毫秒中断尚未执行时，微秒接口应自行补偿一毫秒。 */
    SCB->ICSR = SCB_ICSR_PENDSTSET_Msk;
    SysTick->VAL = SysTick->LOAD - 1440U;
    assert(systick_micros() == 1020U);
    SCB->ICSR = 0U;
    delay_decrement();
    assert(systick_millis() == 1U && systick_micros() == 1020U);
    SysTick->VAL = 0U;
    assert(systick_micros() == 1999U);
    delay_decrement();
    SysTick->VAL = SysTick->LOAD;
    assert(systick_micros() == 2000U);
    puts("SysTick microsecond calculation tests passed");
    return 0;
}

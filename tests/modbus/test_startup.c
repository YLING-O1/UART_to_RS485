/* 执行真实 main 的三条启动失败路径；用跳转模拟退出永久停机循环。 */
#define main firmware_main
#include "../../src/main.c"
#undef main
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>

uint32_t mock_mask;
mock_systick_t mock_systick;
volatile app_health_t g_app_health;
static jmp_buf stopped;
static unsigned failure_stage, led_on, receive_mode, kicks;

void __NOP(void) { longjmp(stopped, 1); }
void __WFI(void) { assert(0); }
void app_health_init(void) { g_app_health.startup_status = APP_HEALTH_STARTUP_BOOTING; }
void app_health_set_startup(app_health_startup_t s) { g_app_health.startup_status = s; }
void app_health_poll(uint32_t now) { (void)now; assert(0); }
void drv_gpio_init(void) { }
ErrStatus drv_clock_init(void) { return failure_stage == 0U ? ERROR : SUCCESS; }
void systick_config(void) { SysTick->CTRL = 7U; }
uint32_t systick_millis(void) { return 0U; }
drv_uart_status_t app_modbus_init(void)
{ return failure_stage == 1U ? DRV_UART_NOT_READY : DRV_UART_OK; }
void app_modbus_poll(void) { assert(0); }
uint32_t app_modbus_faults(void) { return 0U; }
ErrStatus drv_watchdog_init(void) { return ERROR; }
void drv_watchdog_kick(void) { ++kicks; }
void drv_rs485_receive_mode(void) { receive_mode = 1U; }
void drv_led_on(void) { led_on = 1U; }
void drv_led_toggle(void) { led_on ^= 1U; }

int main(void)
{
    for(failure_stage = 0U; failure_stage < 3U; ++failure_stage) {
        mock_mask = led_on = receive_mode = kicks = 0U;
        SysTick->CTRL = 7U;
        if(setjmp(stopped) == 0) {
            (void)firmware_main();
            assert(0);
        }
        assert(g_app_health.startup_status == APP_HEALTH_STARTUP_CLOCK_ERROR + failure_stage);
        assert(SysTick->CTRL == 0U && mock_mask == 1U);
        assert(led_on && receive_mode && kicks == 0U);
    }
    puts("Startup failure tests passed");
    return 0;
}

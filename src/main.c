/*!
    \file    main.c
    \brief   Modbus RTU 转发网关启动与故障状态指示

    \version 2026-02-04, V2.5.0, firmware for GD32E23x
*/

/*
    Copyright (c) 2026, GigaDevice Semiconductor Inc.

    Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

    1. Redistributions of source code must retain the above copyright notice, this
       list of conditions and the following disclaimer.
    2. Redistributions in binary form must reproduce the above copyright notice,
       this list of conditions and the following disclaimer in the documentation
       and/or other materials provided with the distribution.
    3. Neither the name of the copyright holder nor the names of its contributors
       may be used to endorse or promote products derived from this software without
       specific prior written permission.

    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT,
INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY
OF SUCH DAMAGE.
*/

#include "gd32e23x.h"
#include "systick.h"
#include "main.h"
#include "drv_gpio.h"
#include "drv_uart.h"
#include "drv_rs485.h"
#include "drv_watchdog.h"
#include "app_modbus.h"
#include "app_health.h"

/* 所有启动失败共用同一停机路径，避免节拍中断把故障常亮重新变成正常闪烁。 */
static void startup_failed(app_health_startup_t status) __attribute__((noreturn));
static void startup_failed(app_health_startup_t status)
{
    __disable_irq();
    SysTick->CTRL = 0U;
    app_health_set_startup(status);
    drv_rs485_receive_mode();
    drv_led_on();
    /* 不喂狗；如果看门狗已经启动，交由硬件复位。 */
    while(1) {
        __NOP();
    }
}

/*!
    \brief      每 500 毫秒翻转一次 LED 状态
    \param[in]  无
    \param[out] 无
    \retval     无
*/
void led_spark(void)
{
    static uint32_t elapsed_ms = 0U;

    /* 通信故障锁存为常亮；应用可通过 app_modbus_get_stats() 获取详细统计。 */
    if(app_modbus_faults() != 0U) {
        drv_led_on();
        return;
    }

    /* 由 SysTick_Handler 每毫秒调用一次。 */
    if(++elapsed_ms >= 500U) {
        elapsed_ms = 0U;
        drv_led_toggle();
    }
}

/*!
    \brief      主函数
    \param[in]  无
    \param[out] 无
    \retval     无
*/

int main(void)
{
    /* 先保存复位来源；后续任何初始化失败都能通过 SWD 查看启动状态。 */
    app_health_init();

    /* 等待 PLL 启动之前，先将 RS485 设置为接收模式。 */
    drv_gpio_init();
    if(SUCCESS != drv_clock_init()) {
        /* 时钟初始化失败：LED 常亮，RS485 保持接收模式。 */
        startup_failed(APP_HEALTH_STARTUP_CLOCK_ERROR);
    }

    /* 72 MHz / 72000 = 1 kHz；必须在 SystemCoreClock 更新后再进行配置。 */
    systick_config();

    if(DRV_UART_OK != app_modbus_init()) {
        /* 串口初始化失败时停止周期闪烁，并保持 LED 常亮。 */
        startup_failed(APP_HEALTH_STARTUP_MODBUS_ERROR);
    }

    if(SUCCESS != drv_watchdog_init()) {
        /* 看门狗配置失败后不进入业务循环，避免误以为系统具备自恢复能力。 */
        startup_failed(APP_HEALTH_STARTUP_WATCHDOG_ERROR);
    }
    app_health_set_startup(APP_HEALTH_STARTUP_RUNNING);

    while(1) {
        /* Modbus 网关独占两路串口，不与普通字节透传同时运行。 */
        app_modbus_poll();
        app_health_poll(systick_millis());
        /* 主循环完成调度且毫秒节拍前进才喂狗，通信空闲不影响喂狗。 */
        drv_watchdog_kick();
        __WFI();
    }
}

/*!
    \file    gd32e23x_it.c
    \brief   interrupt service routines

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

#include "gd32e23x_it.h"
#include "main.h"
#include "systick.h"
#include "drv_uart.h"
#include "app_health.h"

/*!
    \brief      this function handles NMI exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void NMI_Handler(void)
{
    if(SET == syscfg_flag_get(SYSCFG_SRAM_PCEF)) {
        app_health_fault_reset(APP_HEALTH_FAULT_SRAM_PARITY);
    } else {
        /* HXTAL 监控或 NMI 引脚异常：记录原因后立即复位。 */
        app_health_fault_reset(APP_HEALTH_FAULT_NMI);
    }
}

/*!
    \brief      this function handles HardFault exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void HardFault_Handler(void)
{
    app_health_fault_reset(APP_HEALTH_FAULT_HARDFAULT);
}

/*!
    \brief      this function handles SVC exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void SVC_Handler(void)
{
    /* 本工程不使用操作系统，意外进入 SVC 视为不可恢复故障。 */
    app_health_fault_reset(APP_HEALTH_FAULT_SVC);
}

/*!
    \brief      this function handles PendSV exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void PendSV_Handler(void)
{
    /* 本工程不使用上下文切换，意外进入 PendSV 视为不可恢复故障。 */
    app_health_fault_reset(APP_HEALTH_FAULT_PENDSV);
}

/*!
    \brief      this function handles SysTick exception
    \param[in]  none
    \param[out] none
    \retval     none
*/
void SysTick_Handler(void)
{
    led_spark();
    delay_decrement();
}

/* USART0 的发送和接收分别固定映射到 DMA 通道 1、2。 */
void DMA_Channel1_2_IRQHandler(void)
{
    drv_uart_dma_tx_irq_handler(DRV_UART_RS485);
    drv_uart_dma_rx_irq_handler(DRV_UART_RS485);
}

/* USART1 的发送和接收分别固定映射到 DMA 通道 3、4。 */
void DMA_Channel3_4_IRQHandler(void)
{
    drv_uart_dma_tx_irq_handler(DRV_UART_TTL);
    drv_uart_dma_rx_irq_handler(DRV_UART_TTL);
}

void USART0_IRQHandler(void)
{
    drv_uart_irq_handler(DRV_UART_RS485);
}

void USART1_IRQHandler(void)
{
    drv_uart_irq_handler(DRV_UART_TTL);
}

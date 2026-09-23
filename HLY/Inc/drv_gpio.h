#ifndef UART_TO_RS485_DRV_GPIO_H
#define UART_TO_RS485_DRV_GPIO_H

#include "gd32e23x.h"

#ifdef __cplusplus
extern "C" {
#endif

/* GD32E230G6U6TR，QFN28 封装：板级引脚分配。 */
#define DRV_SYSCLK_HZ          72000000U
#define DRV_AHB_HZ             DRV_SYSCLK_HZ
#define DRV_APB1_HZ            DRV_SYSCLK_HZ
#define DRV_APB2_HZ            DRV_SYSCLK_HZ

#define DRV_RS485_UART         USART0
#define DRV_RS485_UART_RCU     RCU_USART0
#define DRV_RS485_UART_PORT    GPIOB
#define DRV_RS485_TX_PIN       GPIO_PIN_6   /* 第 27 脚 -> U6 的 DI 引脚 */
#define DRV_RS485_RX_PIN       GPIO_PIN_7   /* 第 28 脚 <- U6 的 RO 引脚 */
#define DRV_RS485_UART_AF      GPIO_AF_0
#define DRV_RS485_DIR_PORT     GPIOB
#define DRV_RS485_DIR_PIN      GPIO_PIN_5   /* 第 26 脚 -> U6 的 /RE 和 DE 引脚 */

#define DRV_TTL_UART           USART1
#define DRV_TTL_UART_RCU       RCU_USART1
#define DRV_TTL_UART_PORT      GPIOA
#define DRV_TTL_TX_PIN         GPIO_PIN_2   /* 第 8 脚 -> U8 的第 3 脚 */
#define DRV_TTL_RX_PIN         GPIO_PIN_3   /* 第 9 脚 <- U8 的第 4 脚 */
#define DRV_TTL_UART_AF        GPIO_AF_1

#define DRV_LED_PORT           GPIOB
#define DRV_LED_PIN            GPIO_PIN_4   /* 第 25 脚，低电平点亮 */

/* 启动顺序：drv_gpio_init()、drv_clock_init()、systick_config()。
 * SystemInit 必须先选择 IRC8M（8 MHz），并保持 PLL 关闭。
 * 启动时仅调用一次 drv_clock_init，且须在使用 SysTick、串口和 DMA 之前调用。
 * 返回 SUCCESS：CPU、AHB、APB1、APB2 均为 72 MHz，USART0/USART1 时钟已使能。
 * 返回 ERROR：调用者必须停止初始化，SystemCoreClock 反映实际硬件时钟。
 */
ErrStatus drv_clock_init(void);

/* 仅配置 GPIO 和串口引脚复用；波特率、串口使能和中断需另外配置。
 * 默认状态：LED 熄灭，RS485 处于接收模式，PA13/PA14 保留用于 SWD 调试。
 */
void drv_gpio_init(void);
void drv_led_on(void);
void drv_led_off(void);
void drv_led_toggle(void);
void drv_rs485_receive_mode(void);
/* 发送后必须等到 USART 的 TC 标志置位才能切回接收，不能仅等待 TBE 标志。 */
void drv_rs485_transmit_mode(void);

#ifdef __cplusplus
}
#endif

#endif /* UART_TO_RS485_DRV_GPIO_H */

/**
 * @file drv_watchdog.h
 * @brief GD32 独立看门狗的最小封装。
 */
#ifndef UART_TO_RS485_DRV_WATCHDOG_H
#define UART_TO_RS485_DRV_WATCHDOG_H

#include "gd32e23x.h"

/* IRC40K 存在器件误差，因此实际复位时间只保证约等于该值。 */
#define DRV_WATCHDOG_TIMEOUT_MS 2000U
#define DRV_WATCHDOG_FEED_INTERVAL_MS 10U

/* 配置并立即启动独立看门狗；成功后硬件只能通过复位停止。 */
ErrStatus drv_watchdog_init(void);
/* 在 SysTick 初始化之后调用；仅初始化成功且毫秒节拍前进至少 10 毫秒时刷新。
 * 从主循环完成业务处理后调用，不要从中断调用；正常空闲不要求收到通信数据。
 * 调试暂停时硬件会自动冻结看门狗。
 */
void drv_watchdog_kick(void);

#endif

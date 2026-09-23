#include "drv_gpio.h"

#define DRV_CLOCK_SWITCH_TIMEOUT  100000U
#define DRV_CLOCK_SETTLE_LOOPS    128U

/* 按照厂商 SystemInit 示例，分阶段切换 AHB 时钟。
 * volatile 循环在调试版和发布版中均会保留，无需依赖 SysTick。
 */
static void clock_settle_delay(void)
{
    volatile uint32_t count;
    for(count = 0U; count < DRV_CLOCK_SETTLE_LOOPS; ++count) {
        __NOP();
    }
}

ErrStatus drv_clock_init(void)
{
    uint32_t timeout;

    /* 本板没有外部高速晶振，SystemInit 使用内部 IRC8M 启动。 */
    if((RCU_SCSS_IRC8M != rcu_system_clock_source_get()) ||
       (0U != (RCU_CTL0 & RCU_CTL0_PLLEN))) {
        SystemCoreClockUpdate();
        return ERROR;
    }

    rcu_osci_on(RCU_IRC8M);
    if(SUCCESS != rcu_osci_stab_wait(RCU_IRC8M)) {
        SystemCoreClockUpdate();
        return ERROR;
    }

    /* 提高 CPU 频率之前，先设置 Flash 等待周期。 */
    fmc_wscnt_set(WS_WSCNT_2);
    rcu_ahb_clock_config(RCU_AHB_CKSYS_DIV4);
    rcu_apb1_clock_config(RCU_APB1_CKAHB_DIV1);
    rcu_apb2_clock_config(RCU_APB2_CKAHB_DIV1);

    /* IRC8M 的 8 MHz 经二分频得到 PLL 输入 4 MHz，再经 18 倍频得到 CK_SYS 72 MHz。
     * 同时清除倍频系数的高位，因为 rcu_pll_config 只会清除 PLLMF。
     */
    RCU_CFG0 &= ~(RCU_CFG0_PLLMF4 | RCU_CFG0_PLLDV);
    rcu_pll_config(RCU_PLLSRC_IRC8M_DIV2, RCU_PLL_MUL18);
    rcu_osci_on(RCU_PLL_CK);
    if(SUCCESS != rcu_osci_stab_wait(RCU_PLL_CK)) {
        rcu_osci_off(RCU_PLL_CK);
        rcu_ahb_clock_config(RCU_AHB_CKSYS_DIV1);
        SystemCoreClockUpdate();
        return ERROR;
    }

    rcu_system_clock_source_config(RCU_CKSYSSRC_PLL);
    for(timeout = 0U; timeout < DRV_CLOCK_SWITCH_TIMEOUT; ++timeout) {
        if(RCU_SCSS_PLL == rcu_system_clock_source_get()) {
            break;
        }
    }
    if(DRV_CLOCK_SWITCH_TIMEOUT == timeout) {
        /* 保持较低的 AHB 时钟频率，由主函数安全停止初始化。 */
        SystemCoreClockUpdate();
        return ERROR;
    }

    /* 按照厂商建议，将 HCLK 分阶段从 18 MHz 提升至 36 MHz，最后升至 72 MHz。 */
    clock_settle_delay();
    rcu_ahb_clock_config(RCU_AHB_CKSYS_DIV2);
    clock_settle_delay();
    rcu_ahb_clock_config(RCU_AHB_CKSYS_DIV1);
    SystemCoreClockUpdate();

    /* USART0 使用 APB2 时钟，USART1 使用 APB1 时钟，两者均为 72 MHz。
     * 使能外设时钟不会启动串口发送。
     */
    rcu_usart_clock_config(RCU_USART0SRC_CKAPB2);
    rcu_periph_clock_enable(DRV_RS485_UART_RCU);
    rcu_periph_clock_enable(DRV_TTL_UART_RCU);

    return (DRV_SYSCLK_HZ == SystemCoreClock) ? SUCCESS : ERROR;
}

void drv_gpio_init(void)
{
    rcu_periph_clock_enable(RCU_GPIOA);
    rcu_periph_clock_enable(RCU_GPIOB);

    /* 使能输出前先设置输出锁存值，避免产生毛刺。
     * PB5 为低电平时：/RE=0、DE=0，接收器使能，总线驱动器关闭。
     * PB4 为高电平时：低电平点亮的状态 LED 熄灭。
     */
    gpio_bit_reset(DRV_RS485_DIR_PORT, DRV_RS485_DIR_PIN);
    gpio_bit_set(DRV_LED_PORT, DRV_LED_PIN);
    gpio_output_options_set(GPIOB, GPIO_OTYPE_PP, GPIO_OSPEED_2MHZ,
                            DRV_RS485_DIR_PIN | DRV_LED_PIN);
    gpio_mode_set(GPIOB, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE,
                  DRV_RS485_DIR_PIN | DRV_LED_PIN);

    /* USART0：PB6 发送、PB7 接收，使用 AF0；USART1：PA2 发送、PA3 接收，使用 AF1。
     * GD32E23x 的接收引脚同样使用复用模式，上拉使空闲输入保持高电平。
     */
    gpio_af_set(DRV_RS485_UART_PORT, DRV_RS485_UART_AF,
                DRV_RS485_TX_PIN | DRV_RS485_RX_PIN);
    gpio_output_options_set(DRV_RS485_UART_PORT, GPIO_OTYPE_PP,
                            GPIO_OSPEED_10MHZ,
                            DRV_RS485_TX_PIN | DRV_RS485_RX_PIN);
    gpio_mode_set(DRV_RS485_UART_PORT, GPIO_MODE_AF, GPIO_PUPD_PULLUP,
                  DRV_RS485_TX_PIN | DRV_RS485_RX_PIN);

    gpio_af_set(DRV_TTL_UART_PORT, DRV_TTL_UART_AF,
                DRV_TTL_TX_PIN | DRV_TTL_RX_PIN);
    gpio_output_options_set(DRV_TTL_UART_PORT, GPIO_OTYPE_PP,
                            GPIO_OSPEED_10MHZ,
                            DRV_TTL_TX_PIN | DRV_TTL_RX_PIN);
    gpio_mode_set(DRV_TTL_UART_PORT, GPIO_MODE_AF, GPIO_PUPD_PULLUP,
                  DRV_TTL_TX_PIN | DRV_TTL_RX_PIN);

    /* 保持 PA13/PA14（SWD）、NRST、BOOT0 和未使用引脚的配置不变。 */
}

void drv_led_on(void)
{
    gpio_bit_reset(DRV_LED_PORT, DRV_LED_PIN);
}

void drv_led_off(void)
{
    gpio_bit_set(DRV_LED_PORT, DRV_LED_PIN);
}

void drv_led_toggle(void)
{
    gpio_bit_toggle(DRV_LED_PORT, DRV_LED_PIN);
}

void drv_rs485_receive_mode(void)
{
    gpio_bit_reset(DRV_RS485_DIR_PORT, DRV_RS485_DIR_PIN);
}

void drv_rs485_transmit_mode(void)
{
    gpio_bit_set(DRV_RS485_DIR_PORT, DRV_RS485_DIR_PIN);
}

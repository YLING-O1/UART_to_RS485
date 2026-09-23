#ifndef MODBUS_TEST_GD32_H
#define MODBUS_TEST_GD32_H
#include <stdint.h>
typedef enum { ERROR = 0, SUCCESS = 1 } ErrStatus;
extern uint32_t mock_mask;
static inline uint32_t __get_PRIMASK(void) { return mock_mask; }
static inline void __disable_irq(void) { mock_mask = 1U; }
static inline void __set_PRIMASK(uint32_t mask) { mock_mask = mask; }

#ifdef TEST_HEALTH
extern volatile uint32_t mock_rcu_rstsck;
#define RCU_RSTSCK mock_rcu_rstsck
#define RCU_RSTSCK_V12RSTF   (1UL << 23U)
#define RCU_RSTSCK_OBLRSTF   (1UL << 25U)
#define RCU_RSTSCK_EPRSTF    (1UL << 26U)
#define RCU_RSTSCK_PORRSTF   (1UL << 27U)
#define RCU_RSTSCK_SWRSTF    (1UL << 28U)
#define RCU_RSTSCK_FWDGTRSTF (1UL << 29U)
#define RCU_RSTSCK_WWDGTRSTF (1UL << 30U)
#define RCU_RSTSCK_LPRSTF    (1UL << 31U)
void rcu_all_reset_flag_clear(void);
static inline void __DSB(void) { }
static inline void __NOP(void) { }
static inline void NVIC_SystemReset(void) { }
#endif

#ifdef TEST_WATCHDOG
#define DBG_FWDGT_HOLD 8U
#define FWDGT_PSC_DIV256 6U
void dbg_periph_enable(uint32_t peripheral);
ErrStatus fwdgt_config(uint16_t reload, uint8_t divider);
void fwdgt_counter_reload(void);
#endif

#ifdef TEST_STARTUP
void __NOP(void);
void __WFI(void);
#endif

#if defined(TEST_SYSTICK) || defined(TEST_STARTUP)
typedef struct { volatile uint32_t CTRL, LOAD, VAL; } mock_systick_t;
typedef struct { volatile uint32_t ICSR; } mock_scb_t;
extern mock_systick_t mock_systick;
extern mock_scb_t mock_scb;
extern uint32_t SystemCoreClock;
#define SysTick (&mock_systick)
#define SCB (&mock_scb)
#define SCB_ICSR_PENDSTSET_Msk (1UL << 26U)
#define SysTick_IRQn 0
static inline uint32_t SysTick_Config(uint32_t ticks)
{
    SysTick->LOAD = ticks - 1U;
    SysTick->VAL = ticks - 1U;
    SysTick->CTRL = 7U;
    return 0U;
}
static inline void NVIC_SetPriority(int irq, uint32_t priority)
{ (void)irq; (void)priority; }
#endif
#endif

/* 仅用于主机测试的 USART/DMA 寄存器模型，生产固件继续使用厂商头文件。 */
#ifndef UART_DRIVER_TEST_GD32_H
#define UART_DRIVER_TEST_GD32_H

#include <stddef.h>
#include <stdint.h>

typedef enum { ERROR = 0, SUCCESS = 1 } ErrStatus;
typedef enum { RESET = 0, SET = 1 } FlagStatus;
typedef int rcu_periph_enum;
typedef int IRQn_Type;

#define USART0 0U
#define USART1 1U
#define RCU_USART0 0
#define RCU_USART1 1
#define RCU_DMA 2
#define RCU_CFGCMP 3
#define USART0_IRQn 0
#define USART1_IRQn 1
#define DMA_Channel1_2_IRQn 2
#define DMA_Channel3_4_IRQn 3
#define CK_USART 0U
#define CK_APB1 1U

#define USART_STAT_PERR  (1U << 0)
#define USART_STAT_FERR  (1U << 1)
#define USART_STAT_NERR  (1U << 2)
#define USART_STAT_ORERR (1U << 3)
#define USART_STAT_IDLEF (1U << 4)
#define USART_STAT_RBNE  (1U << 5)
#define USART_STAT_TC    (1U << 6)
#define USART_STAT_TBE   (1U << 7)
#define USART_STAT_BSY   (1U << 16)
#define USART_INTC_IDLEC USART_STAT_IDLEF
#define USART_INTC_TCC   USART_STAT_TC
#define USART_FLAG_RBNE  USART_STAT_RBNE
#define USART_INT_IDLE   USART_STAT_IDLEF
#define USART_INT_TC     USART_STAT_TC
#define USART_INT_ERR    USART_STAT_ORERR
#define USART_INT_PERR   USART_STAT_PERR
#define USART_INT_FLAG_TC USART_INT_TC
#define USART_WL_8BIT 8U
#define USART_WL_9BIT 9U
#define USART_STB_1BIT 1U
#define USART_STB_2BIT 2U
#define USART_PM_NONE 0U
#define USART_PM_EVEN 1U
#define USART_PM_ODD 2U
#define USART_RTS_DISABLE 0U
#define USART_CTS_DISABLE 0U
#define USART_RECEIVE_ENABLE 1U
#define USART_TRANSMIT_ENABLE 1U
#define USART_DENR_DISABLE 0U
#define USART_DENR_ENABLE 1U
#define USART_DENT_DISABLE 0U
#define USART_DENT_ENABLE 1U

#define SYSCFG_DMA_REMAP_USART0TX (1U << 9)
#define SYSCFG_DMA_REMAP_USART0RX (1U << 10)

typedef enum {
    DMA_CH0 = 0,
    DMA_CH1,
    DMA_CH2,
    DMA_CH3,
    DMA_CH4
} dma_channel_enum;

typedef struct {
    uint32_t periph_addr;
    uint32_t periph_width;
    uint32_t memory_addr;
    uint32_t memory_width;
    uint32_t number;
    uint32_t priority;
    uint8_t periph_inc;
    uint8_t memory_inc;
    uint8_t direction;
} dma_parameter_struct;

#define DMA_FLAG_FTF       (1U << 0)
#define DMA_FLAG_HTF       (1U << 1)
#define DMA_FLAG_ERR       (1U << 2)
#define DMA_FLAG_G         (DMA_FLAG_FTF | DMA_FLAG_HTF | DMA_FLAG_ERR)
#define DMA_INT_FLAG_FTF   DMA_FLAG_FTF
#define DMA_INT_FLAG_HTF   DMA_FLAG_HTF
#define DMA_INT_FLAG_ERR   DMA_FLAG_ERR
#define DMA_INT_FTF        DMA_FLAG_FTF
#define DMA_INT_HTF        DMA_FLAG_HTF
#define DMA_INT_ERR        DMA_FLAG_ERR
#define DMA_PERIPHERAL_TO_MEMORY 0U
#define DMA_MEMORY_TO_PERIPHERAL 1U
#define DMA_PERIPH_INCREASE_DISABLE 0U
#define DMA_MEMORY_INCREASE_ENABLE 1U
#define DMA_PERIPHERAL_WIDTH_8BIT 0U
#define DMA_MEMORY_WIDTH_8BIT 0U
#define DMA_PRIORITY_HIGH 2U
#define DMA_PRIORITY_ULTRA_HIGH 3U

typedef struct {
    uint32_t stat, intc, interrupts, baud, word, parity, stop;
    uint32_t rdata, tdata;
    uint8_t enabled, dma_rx, dma_tx, ddre;
} mock_uart_t;

typedef struct {
    dma_parameter_struct config;
    uint32_t count, flags, interrupts;
    uint8_t enabled, circular;
} mock_dma_t;

extern mock_uart_t mock_uart[2];
extern mock_dma_t mock_dma[5];
extern uint32_t mock_mask, SystemCoreClock;

#define USART_STAT(uart)  (mock_uart[(uart)].stat)
#define USART_INTC(uart)  (mock_uart[(uart)].intc)
#define USART_RDATA(uart) (mock_uart[(uart)].rdata)
#define USART_TDATA(uart) (mock_uart[(uart)].tdata)

uint32_t mock_dma_address_encode(const volatile void *address);
void *mock_dma_address_decode(uint32_t token);
#define DRV_UART_DMA_ADDRESS(address) mock_dma_address_encode((const volatile void *)(address))

static inline uint32_t __get_PRIMASK(void) { return mock_mask; }
static inline void __disable_irq(void) { mock_mask = 1U; }
static inline void __set_PRIMASK(uint32_t value) { mock_mask = value; }
static inline void __NOP(void) { }

uint32_t rcu_clock_freq_get(uint32_t clock);
void rcu_periph_clock_enable(rcu_periph_enum clock);
void syscfg_dma_remap_disable(uint32_t remap);
void nvic_irq_disable(IRQn_Type irq);
void nvic_irq_enable(IRQn_Type irq, uint32_t priority);
void NVIC_ClearPendingIRQ(IRQn_Type irq);
void usart_deinit(uint32_t uart);
void usart_baudrate_set(uint32_t uart, uint32_t value);
void usart_word_length_set(uint32_t uart, uint32_t value);
void usart_stop_bit_set(uint32_t uart, uint32_t value);
void usart_parity_config(uint32_t uart, uint32_t value);
void usart_hardware_flow_rts_config(uint32_t uart, uint32_t value);
void usart_hardware_flow_cts_config(uint32_t uart, uint32_t value);
void usart_receive_config(uint32_t uart, uint32_t value);
void usart_transmit_config(uint32_t uart, uint32_t value);
void usart_interrupt_enable(uint32_t uart, uint32_t interrupt);
void usart_interrupt_disable(uint32_t uart, uint32_t interrupt);
void usart_dma_receive_config(uint32_t uart, uint32_t command);
void usart_dma_transmit_config(uint32_t uart, uint32_t command);
void usart_reception_error_dma_disable(uint32_t uart);
void usart_enable(uint32_t uart);
void usart_disable(uint32_t uart);
FlagStatus usart_flag_get(uint32_t uart, uint32_t flag);
FlagStatus usart_interrupt_flag_get(uint32_t uart, uint32_t flag);
uint16_t usart_data_receive(uint32_t uart);

void dma_deinit(dma_channel_enum channel);
void dma_struct_para_init(dma_parameter_struct *parameters);
void dma_init(dma_channel_enum channel, dma_parameter_struct *parameters);
void dma_circulation_enable(dma_channel_enum channel);
void dma_circulation_disable(dma_channel_enum channel);
void dma_channel_enable(dma_channel_enum channel);
void dma_channel_disable(dma_channel_enum channel);
void dma_memory_address_config(dma_channel_enum channel, uint32_t address);
void dma_transfer_number_config(dma_channel_enum channel, uint32_t number);
uint32_t dma_transfer_number_get(dma_channel_enum channel);
FlagStatus dma_flag_get(dma_channel_enum channel, uint32_t flag);
void dma_flag_clear(dma_channel_enum channel, uint32_t flag);
FlagStatus dma_interrupt_flag_get(dma_channel_enum channel, uint32_t flag);
void dma_interrupt_flag_clear(dma_channel_enum channel, uint32_t flag);
void dma_interrupt_enable(dma_channel_enum channel, uint32_t source);

#endif

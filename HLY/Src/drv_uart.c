#include "drv_uart.h"
#include "drv_gpio.h"

#define RX_ERROR_MASK (USART_STAT_PERR | USART_STAT_FERR | \
                       USART_STAT_NERR | USART_STAT_ORERR)

#ifndef DRV_UART_DMA_ADDRESS
#define DRV_UART_DMA_ADDRESS(address) ((uint32_t)(uintptr_t)(address))
#endif

_Static_assert((DRV_UART_RX_DMA_BUFFER_SIZE >= 2U) &&
               ((DRV_UART_RX_DMA_BUFFER_SIZE % 2U) == 0U),
               "UART DMA 接收缓冲区必须是大于等于 2 的偶数");
_Static_assert(DRV_UART_RX_DMA_BUFFER_SIZE <= 0xFFFFU,
               "UART DMA 接收缓冲区超过 DMA 计数器范围");

typedef struct {
    uint32_t peripheral;
    rcu_periph_enum clock;
    IRQn_Type irq;
    dma_channel_enum tx_dma;
    dma_channel_enum rx_dma;
    IRQn_Type dma_irq;
} uart_hardware_t;

typedef struct {
    volatile uint8_t rx[DRV_UART_RX_BUFFER_SIZE];
    volatile uint8_t rx_dma[DRV_UART_RX_DMA_BUFFER_SIZE];
    uint8_t tx[DRV_UART_TX_BUFFER_SIZE];
    volatile uint16_t rx_head;
    volatile uint16_t rx_tail;
    volatile uint16_t rx_dma_position;
    volatile uint16_t tx_length;
    volatile uint8_t ready;
    volatile uint8_t busy;
    volatile uint32_t rx_overflow;
    volatile uint32_t rx_errors;
    volatile uint32_t tx_errors;
    drv_uart_tx_hook_t tx_begin;
    drv_uart_tx_hook_t tx_end;
    drv_uart_rx_hook_t rx_hook;
} uart_state_t;

/* GD32E23x 固定 DMA 映射：USART0 使用通道 1/2，USART1 使用通道 3/4。 */
static const uart_hardware_t hardware[DRV_UART_PORT_COUNT] = {
    {DRV_RS485_UART, DRV_RS485_UART_RCU, USART0_IRQn,
     DMA_CH1, DMA_CH2, DMA_Channel1_2_IRQn},
    {DRV_TTL_UART, DRV_TTL_UART_RCU, USART1_IRQn,
     DMA_CH3, DMA_CH4, DMA_Channel3_4_IRQn}
};
static uart_state_t state[DRV_UART_PORT_COUNT];

static uint8_t valid_port(drv_uart_port_t port)
{
    return (uint32_t)port < (uint32_t)DRV_UART_PORT_COUNT;
}

static uint32_t irq_lock(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    return mask;
}

static uint16_t rx_next(uint16_t index)
{
    return (uint16_t)((index + 1U) % DRV_UART_RX_BUFFER_SIZE);
}

/* 根据循环 DMA 剩余计数，计算下一字节将写入的位置。 */
static uint16_t rx_dma_write_position(drv_uart_port_t port)
{
    uint32_t remaining = dma_transfer_number_get(hardware[port].rx_dma);
    uint32_t position;

    if(remaining > DRV_UART_RX_DMA_BUFFER_SIZE) {
        remaining = DRV_UART_RX_DMA_BUFFER_SIZE;
    }
    position = DRV_UART_RX_DMA_BUFFER_SIZE - remaining;
    if(position == DRV_UART_RX_DMA_BUFFER_SIZE) {
        position = 0U;
    }
    return (uint16_t)position;
}

/* 将一个 DMA 字节交给接收回调，或写入供主循环读取的软件环形缓冲区。 */
static void rx_deliver_byte(drv_uart_port_t port, uint8_t byte)
{
    uart_state_t *s = &state[port];
    uint16_t next;

    if(NULL != s->rx_hook) {
        s->rx_hook(port, byte, 1U, 0U);
        return;
    }

    next = rx_next(s->rx_head);
    if(next == s->rx_tail) {
        ++s->rx_overflow;
    } else {
        s->rx[s->rx_head] = byte;
        s->rx_head = next;
    }
}

/* 消费循环 DMA 中从上次位置到指定位置之间的数据。 */
static void rx_dma_drain_to(drv_uart_port_t port, uint16_t target)
{
    uart_state_t *s = &state[port];

    while(s->rx_dma_position != target) {
        uint16_t position = s->rx_dma_position;
        uint8_t byte = s->rx_dma[position];
        s->rx_dma_position = (uint16_t)((position + 1U) % DRV_UART_RX_DMA_BUFFER_SIZE);
        rx_deliver_byte(port, byte);
    }
}

/* DMA 正好回绕到起点时，位置相同但实际已经写满一整圈，需要按数量消费。 */
static void rx_dma_drain_count(drv_uart_port_t port, uint16_t count)
{
    uart_state_t *s = &state[port];

    while(count-- > 0U) {
        uint16_t position = s->rx_dma_position;
        uint8_t byte = s->rx_dma[position];
        s->rx_dma_position = (uint16_t)((position + 1U) % DRV_UART_RX_DMA_BUFFER_SIZE);
        rx_deliver_byte(port, byte);
    }
}

/* 空闲或配置切换时先清除旧边界标志，再消费 DMA 当前已经写好的字节。 */
static void rx_dma_sync(drv_uart_port_t port)
{
    dma_channel_enum channel = hardware[port].rx_dma;
    uint8_t full = (uint8_t)(SET == dma_flag_get(channel, DMA_FLAG_FTF));
    uint16_t current = rx_dma_write_position(port);

    dma_flag_clear(channel, DMA_FLAG_HTF | DMA_FLAG_FTF);
    if(full) {
        if(0U == state[port].rx_dma_position) {
            rx_dma_drain_count(port, DRV_UART_RX_DMA_BUFFER_SIZE);
        } else {
            rx_dma_drain_to(port, 0U);
        }
    }
    rx_dma_drain_to(port, current);
}

static void rx_notify_error(drv_uart_port_t port, uint32_t errors)
{
    uart_state_t *s = &state[port];

    ++s->rx_errors;
    if(NULL != s->rx_hook) {
        s->rx_hook(port, 0U, 0U, errors);
    }
}

/* DMA 本身出错后丢弃未确认的 DMA 小段并从缓冲区起点重新接收。 */
static void rx_dma_restart(drv_uart_port_t port)
{
    const uart_hardware_t *hw = &hardware[port];
    uart_state_t *s = &state[port];

    usart_dma_receive_config(hw->peripheral, USART_DENR_DISABLE);
    dma_channel_disable(hw->rx_dma);
    dma_flag_clear(hw->rx_dma, DMA_FLAG_G);
    dma_memory_address_config(hw->rx_dma, DRV_UART_DMA_ADDRESS(&s->rx_dma[0]));
    dma_transfer_number_config(hw->rx_dma, DRV_UART_RX_DMA_BUFFER_SIZE);
    s->rx_dma_position = 0U;
    dma_channel_enable(hw->rx_dma);
    usart_dma_receive_config(hw->peripheral, USART_DENR_ENABLE);
}

static void dma_channels_init(drv_uart_port_t port)
{
    const uart_hardware_t *hw = &hardware[port];
    uart_state_t *s = &state[port];
    dma_parameter_struct dma_init_struct;

    dma_channel_disable(hw->rx_dma);
    dma_deinit(hw->rx_dma);
    dma_struct_para_init(&dma_init_struct);
    dma_init_struct.periph_addr = DRV_UART_DMA_ADDRESS(&USART_RDATA(hw->peripheral));
    dma_init_struct.periph_width = DMA_PERIPHERAL_WIDTH_8BIT;
    dma_init_struct.memory_addr = DRV_UART_DMA_ADDRESS(&s->rx_dma[0]);
    dma_init_struct.memory_width = DMA_MEMORY_WIDTH_8BIT;
    dma_init_struct.number = DRV_UART_RX_DMA_BUFFER_SIZE;
    dma_init_struct.priority = DMA_PRIORITY_ULTRA_HIGH;
    dma_init_struct.periph_inc = DMA_PERIPH_INCREASE_DISABLE;
    dma_init_struct.memory_inc = DMA_MEMORY_INCREASE_ENABLE;
    dma_init_struct.direction = DMA_PERIPHERAL_TO_MEMORY;
    dma_init(hw->rx_dma, &dma_init_struct);
    dma_circulation_enable(hw->rx_dma);
    dma_interrupt_enable(hw->rx_dma, DMA_INT_HTF | DMA_INT_FTF | DMA_INT_ERR);
    dma_flag_clear(hw->rx_dma, DMA_FLAG_G);

    dma_channel_disable(hw->tx_dma);
    dma_deinit(hw->tx_dma);
    dma_struct_para_init(&dma_init_struct);
    dma_init_struct.periph_addr = DRV_UART_DMA_ADDRESS(&USART_TDATA(hw->peripheral));
    dma_init_struct.periph_width = DMA_PERIPHERAL_WIDTH_8BIT;
    dma_init_struct.memory_addr = DRV_UART_DMA_ADDRESS(&s->tx[0]);
    dma_init_struct.memory_width = DMA_MEMORY_WIDTH_8BIT;
    dma_init_struct.number = 0U;
    dma_init_struct.priority = DMA_PRIORITY_HIGH;
    dma_init_struct.periph_inc = DMA_PERIPH_INCREASE_DISABLE;
    dma_init_struct.memory_inc = DMA_MEMORY_INCREASE_ENABLE;
    dma_init_struct.direction = DMA_MEMORY_TO_PERIPHERAL;
    dma_init(hw->tx_dma, &dma_init_struct);
    dma_circulation_disable(hw->tx_dma);
    dma_interrupt_enable(hw->tx_dma, DMA_INT_FTF | DMA_INT_ERR);
    dma_flag_clear(hw->tx_dma, DMA_FLAG_G);
}

drv_uart_status_t drv_uart_init(drv_uart_port_t port, uint32_t baudrate,
                               drv_uart_tx_hook_t tx_begin,
                               drv_uart_tx_hook_t tx_end)
{
    uint32_t clock_hz, divider, mask, uart;
    uart_state_t *s;
    const uart_hardware_t *hw;

    if(!valid_port(port) || (0U == baudrate)) {
        return DRV_UART_INVALID_ARGUMENT;
    }
    /* 厂商波特率配置函数默认采用 16 倍过采样和 16 位分频值。 */
    clock_hz = rcu_clock_freq_get((DRV_UART_RS485 == port) ? CK_USART : CK_APB1);
    if((0U == clock_hz) || (baudrate > clock_hz / 16U)) {
        return DRV_UART_INVALID_ARGUMENT;
    }
    divider = (clock_hz + baudrate / 2U) / baudrate;
    if((divider < 16U) || (divider > 0xFFFFU)) {
        return DRV_UART_INVALID_ARGUMENT;
    }

    s = &state[port];
    hw = &hardware[port];
    uart = hw->peripheral;
    mask = irq_lock();
    if(s->busy) {
        __set_PRIMASK(mask);
        return DRV_UART_BUSY;
    }

    nvic_irq_disable(hw->irq);
    nvic_irq_disable(hw->dma_irq);
    rcu_periph_clock_enable(hw->clock);
    rcu_periph_clock_enable(RCU_DMA);
    if(DRV_UART_RS485 == port) {
        /* 强制 USART0 使用默认通道 1/2，避免与 USART1 的通道 3/4 冲突。 */
        rcu_periph_clock_enable(RCU_CFGCMP);
        syscfg_dma_remap_disable(SYSCFG_DMA_REMAP_USART0TX |
                                 SYSCFG_DMA_REMAP_USART0RX);
    }
    usart_deinit(uart);
    s->ready = 0U;
    s->rx_head = 0U;
    s->rx_tail = 0U;
    s->rx_dma_position = 0U;
    s->tx_length = 0U;
    s->busy = 0U;
    s->rx_overflow = 0U;
    s->rx_errors = 0U;
    s->tx_errors = 0U;
    s->tx_begin = tx_begin;
    s->tx_end = tx_end;
    s->rx_hook = NULL;

    dma_channels_init(port);
    usart_baudrate_set(uart, baudrate);
    usart_word_length_set(uart, USART_WL_8BIT);
    usart_stop_bit_set(uart, USART_STB_1BIT);
    usart_parity_config(uart, USART_PM_NONE);
    usart_hardware_flow_rts_config(uart, USART_RTS_DISABLE);
    usart_hardware_flow_cts_config(uart, USART_CTS_DISABLE);
    usart_receive_config(uart, USART_RECEIVE_ENABLE);
    usart_transmit_config(uart, USART_TRANSMIT_ENABLE);
    /* 发生接收错误时先暂停 DMA，防止错误字符被当成正常数据搬入内存。 */
    usart_reception_error_dma_disable(uart);
    usart_dma_receive_config(uart, USART_DENR_ENABLE);
    usart_dma_transmit_config(uart, USART_DENT_DISABLE);
    if(NULL != s->tx_end) {
        s->tx_end();
    }
    /* 这些标志写 1 清零；直接写入待清除位，不执行读改写。 */
    USART_INTC(uart) = RX_ERROR_MASK | USART_INTC_IDLEC | USART_INTC_TCC;
    usart_interrupt_enable(uart, USART_INT_IDLE);
    usart_interrupt_enable(uart, USART_INT_ERR);
    usart_interrupt_enable(uart, USART_INT_PERR);
    NVIC_ClearPendingIRQ(hw->irq);
    NVIC_ClearPendingIRQ(hw->dma_irq);
    s->ready = 1U;
    dma_channel_enable(hw->rx_dma);
    usart_enable(uart);
    nvic_irq_enable(hw->dma_irq, 1U);
    nvic_irq_enable(hw->irq, 1U);
    __set_PRIMASK(mask);
    return DRV_UART_OK;
}

drv_uart_status_t drv_uart_set_rx_hook(drv_uart_port_t port, drv_uart_rx_hook_t hook)
{
    uint32_t mask;

    if(!valid_port(port)) {
        return DRV_UART_INVALID_ARGUMENT;
    }
    mask = irq_lock();
    if(!state[port].ready) {
        __set_PRIMASK(mask);
        return DRV_UART_NOT_READY;
    }
    /* 切换接收去向前先提交 DMA 中已经完成的字节，避免改变字节归属。 */
    rx_dma_sync(port);
    state[port].rx_hook = hook;
    state[port].rx_tail = state[port].rx_head;
    __set_PRIMASK(mask);
    return DRV_UART_OK;
}

drv_uart_status_t drv_uart_set_format(drv_uart_port_t port, drv_uart_format_t format)
{
    uint32_t mask, uart;
    const uart_hardware_t *hw;

    if(!valid_port(port) || ((uint32_t)format > DRV_UART_8O1)) {
        return DRV_UART_INVALID_ARGUMENT;
    }
    mask = irq_lock();
    if(!state[port].ready || state[port].busy) {
        drv_uart_status_t result = state[port].busy ? DRV_UART_BUSY : DRV_UART_NOT_READY;
        __set_PRIMASK(mask);
        return result;
    }
    hw = &hardware[port];
    uart = hw->peripheral;
    usart_dma_receive_config(uart, USART_DENR_DISABLE);
    dma_channel_disable(hw->rx_dma);
    rx_dma_sync(port);
    usart_disable(uart);
    /* 启用校验时，硬件字长包含校验位：9 位配置提供 8 位有效数据。 */
    usart_word_length_set(uart, (format >= DRV_UART_8E1) ? USART_WL_9BIT : USART_WL_8BIT);
    usart_parity_config(uart, (format == DRV_UART_8E1) ? USART_PM_EVEN :
                             (format == DRV_UART_8O1) ? USART_PM_ODD : USART_PM_NONE);
    usart_stop_bit_set(uart, (format == DRV_UART_8N2) ? USART_STB_2BIT : USART_STB_1BIT);
    USART_INTC(uart) = RX_ERROR_MASK | USART_INTC_IDLEC;
    dma_channel_enable(hw->rx_dma);
    usart_dma_receive_config(uart, USART_DENR_ENABLE);
    usart_enable(uart);
    __set_PRIMASK(mask);
    return DRV_UART_OK;
}

uint8_t drv_uart_rx_active(drv_uart_port_t port)
{
    uint32_t status;

    if(!valid_port(port) || !state[port].ready) {
        return 0U;
    }
    status = USART_STAT(hardware[port].peripheral);
    return (uint8_t)((0U != (status & (USART_STAT_BSY | USART_STAT_RBNE))) ||
                     (rx_dma_write_position(port) != state[port].rx_dma_position) ||
                     (SET == dma_flag_get(hardware[port].rx_dma,
                                          DMA_FLAG_HTF | DMA_FLAG_FTF)));
}

drv_uart_status_t drv_uart_send(drv_uart_port_t port, const uint8_t *data,
                               size_t length)
{
    uint32_t mask, uart;
    uart_state_t *s;
    const uart_hardware_t *hw;
    size_t i;

    if(!valid_port(port) || (length > DRV_UART_TX_BUFFER_SIZE) ||
       ((NULL == data) && (0U != length))) {
        return DRV_UART_INVALID_ARGUMENT;
    }
    s = &state[port];
    hw = &hardware[port];
    uart = hw->peripheral;
    mask = irq_lock();
    if(!s->ready) {
        __set_PRIMASK(mask);
        return DRV_UART_NOT_READY;
    }
    if(0U == length) {
        __set_PRIMASK(mask);
        return DRV_UART_OK;
    }
    if(s->busy) {
        __set_PRIMASK(mask);
        return DRV_UART_BUSY;
    }
    for(i = 0U; i < length; ++i) {
        s->tx[i] = data[i];
    }
    s->tx_length = (uint16_t)length;
    s->busy = 1U;
    if(NULL != s->tx_begin) {
        s->tx_begin();
    }

    usart_dma_transmit_config(uart, USART_DENT_DISABLE);
    dma_channel_disable(hw->tx_dma);
    dma_flag_clear(hw->tx_dma, DMA_FLAG_G);
    dma_memory_address_config(hw->tx_dma, DRV_UART_DMA_ADDRESS(&s->tx[0]));
    dma_transfer_number_config(hw->tx_dma, (uint32_t)length);
    usart_interrupt_disable(uart, USART_INT_TC);
    USART_INTC(uart) = USART_INTC_TCC;
    dma_channel_enable(hw->tx_dma);
    usart_dma_transmit_config(uart, USART_DENT_ENABLE);
    __set_PRIMASK(mask);
    return DRV_UART_OK;
}

uint8_t drv_uart_tx_busy(drv_uart_port_t port)
{
    return valid_port(port) ? state[port].busy : 0U;
}

/* 调用者已经关闭中断；截断 DMA 和移位寄存器，并恢复端口空闲方向。 */
static void abort_tx_locked(drv_uart_port_t port, uint8_t dma_error)
{
    const uart_hardware_t *hw = &hardware[port];
    uart_state_t *s = &state[port];
    uint32_t uart = hw->peripheral;

    usart_dma_transmit_config(uart, USART_DENT_DISABLE);
    dma_channel_disable(hw->tx_dma);
    dma_flag_clear(hw->tx_dma, DMA_FLAG_G);
    usart_interrupt_disable(uart, USART_INT_TC);
    rx_dma_sync(port);
    /* 关闭 UEN 会清空发送器，包括发送移位寄存器。 */
    usart_disable(uart);
    s->tx_length = 0U;
    if(NULL != s->tx_end) {
        s->tx_end();
    }
    if(SET == usart_flag_get(uart, USART_FLAG_RBNE)) {
        (void)usart_data_receive(uart);
    }
    USART_INTC(uart) = RX_ERROR_MASK | USART_INTC_IDLEC | USART_INTC_TCC;
    if(dma_error) {
        ++s->tx_errors;
    }
    s->busy = 0U;
    usart_enable(uart);
}

drv_uart_status_t drv_uart_abort_tx(drv_uart_port_t port)
{
    uint32_t mask;

    if(!valid_port(port)) {
        return DRV_UART_INVALID_ARGUMENT;
    }
    mask = irq_lock();
    if(!state[port].ready) {
        __set_PRIMASK(mask);
        return DRV_UART_NOT_READY;
    }
    if(state[port].busy) {
        abort_tx_locked(port, 0U);
    }
    __set_PRIMASK(mask);
    return DRV_UART_OK;
}

size_t drv_uart_available(drv_uart_port_t port)
{
    uint32_t mask;
    size_t count;

    if(!valid_port(port)) {
        return 0U;
    }
    mask = irq_lock();
    count = (state[port].rx_head + DRV_UART_RX_BUFFER_SIZE -
             state[port].rx_tail) % DRV_UART_RX_BUFFER_SIZE;
    __set_PRIMASK(mask);
    return count;
}

size_t drv_uart_read(drv_uart_port_t port, uint8_t *data, size_t capacity)
{
    size_t count = 0U;
    uint32_t mask;
    uart_state_t *s;

    if(!valid_port(port) || (NULL == data)) {
        return 0U;
    }
    s = &state[port];
    /* 每次仅在处理一个字节时进入临界区，以缩短 DMA/USART 中断等待时间。 */
    while(count < capacity) {
        mask = irq_lock();
        if(s->rx_tail == s->rx_head) {
            __set_PRIMASK(mask);
            break;
        }
        data[count++] = s->rx[s->rx_tail];
        s->rx_tail = rx_next(s->rx_tail);
        __set_PRIMASK(mask);
    }
    return count;
}

void drv_uart_rx_clear(drv_uart_port_t port)
{
    uint32_t mask;

    if(valid_port(port)) {
        mask = irq_lock();
        /* 同时跳过 DMA 中已经收到但尚未提交的字节。 */
        dma_flag_clear(hardware[port].rx_dma, DMA_FLAG_HTF | DMA_FLAG_FTF);
        state[port].rx_dma_position = rx_dma_write_position(port);
        state[port].rx_tail = state[port].rx_head;
        __set_PRIMASK(mask);
    }
}

drv_uart_status_t drv_uart_get_stats(drv_uart_port_t port, drv_uart_stats_t *stats)
{
    uint32_t mask;

    if(!valid_port(port) || (NULL == stats)) {
        return DRV_UART_INVALID_ARGUMENT;
    }
    mask = irq_lock();
    stats->rx_overflow = state[port].rx_overflow;
    stats->rx_errors = state[port].rx_errors;
    stats->tx_errors = state[port].tx_errors;
    __set_PRIMASK(mask);
    return DRV_UART_OK;
}

void drv_uart_irq_handler(drv_uart_port_t port)
{
    uart_state_t *s;
    uint32_t uart, status, errors;

    if(!valid_port(port) || !state[port].ready) {
        return;
    }
    s = &state[port];
    uart = hardware[port].peripheral;
    status = USART_STAT(uart);
    errors = status & RX_ERROR_MASK;

    if(0U != errors) {
        /* DDRE 已暂停错误字符的 DMA 请求；先提交此前的正确字节，再丢弃错误字符。 */
        rx_dma_sync(port);
        if(0U != (status & USART_STAT_RBNE)) {
            (void)usart_data_receive(uart);
        }
        USART_INTC(uart) = errors;
        rx_notify_error(port, errors);
        usart_dma_receive_config(uart, USART_DENR_ENABLE);
    }

    if(0U != (status & USART_STAT_IDLEF)) {
        USART_INTC(uart) = USART_INTC_IDLEC;
        rx_dma_sync(port);
    }

    if(SET == usart_interrupt_flag_get(uart, USART_INT_FLAG_TC)) {
        usart_interrupt_disable(uart, USART_INT_TC);
        USART_INTC(uart) = USART_INTC_TCC;
        if(s->busy) {
            if(NULL != s->tx_end) {
                s->tx_end();
            }
            s->tx_length = 0U;
            s->busy = 0U;
        }
    }
}

void drv_uart_dma_tx_irq_handler(drv_uart_port_t port)
{
    const uart_hardware_t *hw;
    uart_state_t *s;
    uint32_t uart;

    if(!valid_port(port) || !state[port].ready) {
        return;
    }
    hw = &hardware[port];
    s = &state[port];
    uart = hw->peripheral;

    if(SET == dma_interrupt_flag_get(hw->tx_dma, DMA_INT_FLAG_ERR)) {
        dma_interrupt_flag_clear(hw->tx_dma, DMA_INT_FLAG_ERR);
        if(s->busy) {
            abort_tx_locked(port, 1U);
        }
        return;
    }

    if(SET == dma_interrupt_flag_get(hw->tx_dma, DMA_INT_FLAG_FTF)) {
        dma_interrupt_flag_clear(hw->tx_dma, DMA_INT_FLAG_FTF);
        usart_dma_transmit_config(uart, USART_DENT_DISABLE);
        dma_channel_disable(hw->tx_dma);
        if(s->busy) {
            /* DMA 完成只表示最后一字节已写入 TDATA，仍须等待停止位发送完成。 */
            usart_interrupt_enable(uart, USART_INT_TC);
        }
    }
}

void drv_uart_dma_rx_irq_handler(drv_uart_port_t port)
{
    const uart_hardware_t *hw;
    uint8_t half, full;
    uint16_t current;

    if(!valid_port(port) || !state[port].ready) {
        return;
    }
    hw = &hardware[port];
    if(SET == dma_interrupt_flag_get(hw->rx_dma, DMA_INT_FLAG_ERR)) {
        dma_interrupt_flag_clear(hw->rx_dma, DMA_INT_FLAG_ERR);
        rx_dma_restart(port);
        rx_notify_error(port, DRV_UART_ERROR_DMA);
        return;
    }

    half = (uint8_t)(SET == dma_interrupt_flag_get(hw->rx_dma, DMA_INT_FLAG_HTF));
    full = (uint8_t)(SET == dma_interrupt_flag_get(hw->rx_dma, DMA_INT_FLAG_FTF));
    if(!half && !full) {
        return;
    }
    current = rx_dma_write_position(port);
    if(half) {
        dma_interrupt_flag_clear(hw->rx_dma, DMA_INT_FLAG_HTF);
    }
    if(full) {
        dma_interrupt_flag_clear(hw->rx_dma, DMA_INT_FLAG_FTF);
    }

    /* 接收回调用于 RTU 分帧时，不在半区边界拆批，避免把 DMA 批次误判为字符间隔。
     * 没有回调的原始字节流仍在半满时提交，以降低主循环读取延迟。
     */
    if(full) {
        if(0U == state[port].rx_dma_position) {
            rx_dma_drain_count(port, DRV_UART_RX_DMA_BUFFER_SIZE);
        } else {
            rx_dma_drain_to(port, 0U);
        }
        rx_dma_drain_to(port, current);
    } else if(half && (NULL == state[port].rx_hook)) {
        rx_dma_drain_to(port, DRV_UART_RX_DMA_BUFFER_SIZE / 2U);
        rx_dma_drain_to(port, current);
    }
}

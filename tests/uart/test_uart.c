/* 链接真实 drv_uart/drv_rs485，模拟 USART 与 DMA，检查收发和方向控制顺序。 */
#include "drv_uart.h"
#include "drv_rs485.h"
#include "drv_gpio.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define MOCK_DMA_ADDRESS_COUNT 32U

mock_uart_t mock_uart[2];
mock_dma_t mock_dma[5];
uint32_t mock_mask, SystemCoreClock = 72000000U;

static const volatile void *dma_addresses[MOCK_DMA_ADDRESS_COUNT];
static unsigned dma_address_count;
static unsigned de, direction_changes, sent, rx_events;
static uint8_t wire[512], last_byte, last_has_data;
static uint32_t last_errors;

uint32_t mock_dma_address_encode(const volatile void *address)
{
    unsigned i;

    for(i = 0U; i < dma_address_count; ++i) {
        if(dma_addresses[i] == address) {
            return i + 1U;
        }
    }
    assert(dma_address_count < MOCK_DMA_ADDRESS_COUNT);
    dma_addresses[dma_address_count] = address;
    return ++dma_address_count;
}

void *mock_dma_address_decode(uint32_t token)
{
    assert(token > 0U && token <= dma_address_count);
    return (void *)(uintptr_t)dma_addresses[token - 1U];
}

uint32_t rcu_clock_freq_get(uint32_t clock) { (void)clock; return SystemCoreClock; }
void rcu_periph_clock_enable(rcu_periph_enum clock) { (void)clock; }
void syscfg_dma_remap_disable(uint32_t remap) { (void)remap; }
void nvic_irq_disable(IRQn_Type irq) { (void)irq; }
void nvic_irq_enable(IRQn_Type irq, uint32_t priority) { (void)irq; (void)priority; }
void NVIC_ClearPendingIRQ(IRQn_Type irq) { (void)irq; }

void usart_deinit(uint32_t uart) { memset(&mock_uart[uart], 0, sizeof(mock_uart[uart])); }
void usart_baudrate_set(uint32_t uart, uint32_t value) { mock_uart[uart].baud = value; }
void usart_word_length_set(uint32_t uart, uint32_t value) { mock_uart[uart].word = value; }
void usart_stop_bit_set(uint32_t uart, uint32_t value) { mock_uart[uart].stop = value; }
void usart_parity_config(uint32_t uart, uint32_t value) { mock_uart[uart].parity = value; }
void usart_hardware_flow_rts_config(uint32_t uart, uint32_t value)
{ (void)uart; (void)value; }
void usart_hardware_flow_cts_config(uint32_t uart, uint32_t value)
{ (void)uart; (void)value; }
void usart_receive_config(uint32_t uart, uint32_t value) { (void)uart; (void)value; }
void usart_transmit_config(uint32_t uart, uint32_t value) { (void)uart; (void)value; }
void usart_interrupt_enable(uint32_t uart, uint32_t interrupt)
{ mock_uart[uart].interrupts |= interrupt; }
void usart_interrupt_disable(uint32_t uart, uint32_t interrupt)
{ mock_uart[uart].interrupts &= ~interrupt; }
void usart_dma_receive_config(uint32_t uart, uint32_t command)
{ mock_uart[uart].dma_rx = (uint8_t)command; }
void usart_dma_transmit_config(uint32_t uart, uint32_t command)
{ mock_uart[uart].dma_tx = (uint8_t)command; }
void usart_reception_error_dma_disable(uint32_t uart)
{ mock_uart[uart].enabled = 0U; mock_uart[uart].ddre = 1U; }
void usart_enable(uint32_t uart) { mock_uart[uart].enabled = 1U; }
void usart_disable(uint32_t uart) { mock_uart[uart].enabled = 0U; }

static void apply_uart_clear(uint32_t uart)
{
    mock_uart[uart].stat &= ~mock_uart[uart].intc;
    mock_uart[uart].intc = 0U;
}

FlagStatus usart_flag_get(uint32_t uart, uint32_t flag)
{
    apply_uart_clear(uart);
    return (mock_uart[uart].stat & flag) ? SET : RESET;
}

FlagStatus usart_interrupt_flag_get(uint32_t uart, uint32_t flag)
{
    apply_uart_clear(uart);
    return (mock_uart[uart].stat & mock_uart[uart].interrupts & flag) ? SET : RESET;
}

uint16_t usart_data_receive(uint32_t uart)
{
    mock_uart[uart].stat &= ~USART_STAT_RBNE;
    return (uint16_t)mock_uart[uart].rdata;
}

void dma_deinit(dma_channel_enum channel)
{
    memset(&mock_dma[channel], 0, sizeof(mock_dma[channel]));
}

void dma_struct_para_init(dma_parameter_struct *parameters)
{
    memset(parameters, 0, sizeof(*parameters));
}

void dma_init(dma_channel_enum channel, dma_parameter_struct *parameters)
{
    mock_dma[channel].config = *parameters;
    mock_dma[channel].count = parameters->number;
}

void dma_circulation_enable(dma_channel_enum channel) { mock_dma[channel].circular = 1U; }
void dma_circulation_disable(dma_channel_enum channel) { mock_dma[channel].circular = 0U; }
void dma_channel_enable(dma_channel_enum channel) { mock_dma[channel].enabled = 1U; }
void dma_channel_disable(dma_channel_enum channel) { mock_dma[channel].enabled = 0U; }
void dma_memory_address_config(dma_channel_enum channel, uint32_t address)
{ mock_dma[channel].config.memory_addr = address; }
void dma_transfer_number_config(dma_channel_enum channel, uint32_t number)
{ mock_dma[channel].config.number = number; mock_dma[channel].count = number; }
uint32_t dma_transfer_number_get(dma_channel_enum channel) { return mock_dma[channel].count; }
FlagStatus dma_flag_get(dma_channel_enum channel, uint32_t flag)
{ return (mock_dma[channel].flags & flag) ? SET : RESET; }
void dma_flag_clear(dma_channel_enum channel, uint32_t flag)
{ mock_dma[channel].flags &= ~flag; }
FlagStatus dma_interrupt_flag_get(dma_channel_enum channel, uint32_t flag)
{
    return ((mock_dma[channel].flags & flag) &&
            (mock_dma[channel].interrupts & flag)) ? SET : RESET;
}
void dma_interrupt_flag_clear(dma_channel_enum channel, uint32_t flag)
{ mock_dma[channel].flags &= ~flag; }
void dma_interrupt_enable(dma_channel_enum channel, uint32_t source)
{ mock_dma[channel].interrupts |= source; }

void drv_rs485_transmit_mode(void) { de = 1U; ++direction_changes; }
void drv_rs485_receive_mode(void) { de = 0U; ++direction_changes; }

static dma_channel_enum rx_channel(drv_uart_port_t port)
{
    return (DRV_UART_RS485 == port) ? DMA_CH2 : DMA_CH4;
}

static dma_channel_enum tx_channel(drv_uart_port_t port)
{
    return (DRV_UART_RS485 == port) ? DMA_CH1 : DMA_CH3;
}

static void receive_event(drv_uart_port_t port, uint8_t byte,
                          uint8_t has_data, uint32_t errors)
{
    assert(port == DRV_UART_TTL);
    ++rx_events;
    last_byte = byte;
    last_has_data = has_data;
    last_errors = errors;
}

static void uart_irq(drv_uart_port_t port, uint32_t status)
{
    apply_uart_clear((uint32_t)port);
    mock_uart[port].stat = status;
    if((status & (USART_STAT_PERR | USART_STAT_FERR |
                  USART_STAT_NERR | USART_STAT_ORERR)) && mock_uart[port].ddre) {
        mock_uart[port].dma_rx = 0U;
    }
    drv_uart_irq_handler(port);
    apply_uart_clear((uint32_t)port);
}

/* 模拟外设请求把接收字节写入循环 DMA；边界到达时立即执行对应 DMA 中断。 */
static void dma_receive(drv_uart_port_t port, const uint8_t *data, size_t length)
{
    dma_channel_enum channel = rx_channel(port);
    mock_dma_t *dma = &mock_dma[channel];
    uint8_t *memory = mock_dma_address_decode(dma->config.memory_addr);
    size_t i;

    assert(dma->enabled && dma->circular && mock_uart[port].dma_rx);
    for(i = 0U; i < length; ++i) {
        uint32_t position = dma->config.number - dma->count;
        memory[position] = data[i];
        --dma->count;
        if(dma->count == dma->config.number / 2U) {
            dma->flags |= DMA_FLAG_HTF;
            drv_uart_dma_rx_irq_handler(port);
        }
        if(dma->count == 0U) {
            dma->flags |= DMA_FLAG_FTF;
            if(dma->circular) {
                dma->count = dma->config.number;
            }
            drv_uart_dma_rx_irq_handler(port);
        }
    }
}

static void dma_transmit_all(drv_uart_port_t port)
{
    dma_channel_enum channel = tx_channel(port);
    mock_dma_t *dma = &mock_dma[channel];
    const uint8_t *memory = mock_dma_address_decode(dma->config.memory_addr);
    uint32_t length = dma->count;
    uint32_t i;

    assert(dma->enabled && mock_uart[port].dma_tx);
    for(i = 0U; i < length; ++i) {
        if(DRV_UART_RS485 == port) {
            assert(de);
        }
        assert(sent < sizeof(wire));
        mock_uart[port].tdata = memory[i];
        wire[sent++] = memory[i];
    }
    dma->count = 0U;
    dma->flags |= DMA_FLAG_FTF;
    drv_uart_dma_tx_irq_handler(port);
}

int main(void)
{
    uint8_t bytes[DRV_UART_TX_BUFFER_SIZE];
    uint8_t received[8];
    drv_uart_stats_t stats;
    unsigned before;
    size_t i;

    for(i = 0U; i < sizeof(bytes); ++i) {
        bytes[i] = (uint8_t)i;
    }

    assert(drv_rs485_init(9600U) == DRV_UART_OK && !de);
    assert(drv_uart_init(DRV_UART_TTL, 115200U, NULL, NULL) == DRV_UART_OK);
    assert(mock_uart[0].baud == 9600U && mock_uart[1].baud == 115200U);
    assert(mock_dma[DMA_CH2].enabled && mock_dma[DMA_CH2].circular);
    assert(mock_dma[DMA_CH4].enabled && mock_dma[DMA_CH4].circular);
    assert(mock_dma[DMA_CH2].count == DRV_UART_RX_DMA_BUFFER_SIZE);
    assert(mock_dma[DMA_CH4].count == DRV_UART_RX_DMA_BUFFER_SIZE);
    assert(mock_uart[0].interrupts & USART_INT_IDLE);
    assert(mock_uart[1].interrupts & USART_INT_IDLE);

    for(unsigned format = DRV_UART_8N1; format <= DRV_UART_8O1; ++format) {
        assert(drv_uart_set_format(DRV_UART_RS485, (drv_uart_format_t)format) == DRV_UART_OK);
        assert(mock_uart[0].word == (format >= DRV_UART_8E1 ? 9U : 8U));
        assert(mock_uart[0].stop == (format == DRV_UART_8N2 ? 2U : 1U));
        assert(mock_uart[0].parity == (format == DRV_UART_8E1 ? USART_PM_EVEN :
                                      format == DRV_UART_8O1 ? USART_PM_ODD : USART_PM_NONE));
    }

    before = direction_changes;
    assert(drv_rs485_send(NULL, 0U) == DRV_UART_OK);
    assert(drv_rs485_send(bytes, sizeof(bytes) + 1U) == DRV_UART_INVALID_ARGUMENT);
    assert(direction_changes == before && !de);
    assert(drv_rs485_send(bytes, sizeof(bytes)) == DRV_UART_OK && de);
    assert(drv_rs485_send(bytes, 1U) == DRV_UART_BUSY);
    assert(drv_uart_set_format(DRV_UART_RS485, DRV_UART_8N1) == DRV_UART_BUSY);
    assert(mock_dma[DMA_CH1].enabled && mock_dma[DMA_CH1].count == sizeof(bytes));
    dma_transmit_all(DRV_UART_RS485);
    assert(sent == sizeof(bytes) && !memcmp(wire, bytes, sizeof(bytes)));
    assert(de && drv_rs485_tx_busy());
    assert(!mock_dma[DMA_CH1].enabled && !mock_uart[0].dma_tx);
    assert(mock_uart[0].interrupts & USART_INT_TC);
    uart_irq(DRV_UART_RS485, USART_STAT_TC);
    assert(!de && !drv_rs485_tx_busy());

    assert(drv_rs485_send(bytes, 1U) == DRV_UART_OK && de);
    assert(drv_rs485_abort_tx() == DRV_UART_OK && !de && !drv_rs485_tx_busy());
    assert(!mock_dma[DMA_CH1].enabled && !mock_uart[0].dma_tx);

    assert(drv_uart_set_rx_hook(DRV_UART_TTL, receive_event) == DRV_UART_OK);
    dma_receive(DRV_UART_TTL, (const uint8_t[]){0xA5U}, 1U);
    assert(rx_events == 0U && drv_uart_rx_active(DRV_UART_TTL));
    uart_irq(DRV_UART_TTL, USART_STAT_IDLEF);
    assert(rx_events == 1U && last_byte == 0xA5U && last_has_data && !last_errors);
    assert(!drv_uart_rx_active(DRV_UART_TTL));

    mock_uart[1].rdata = 0x5AU;
    uart_irq(DRV_UART_TTL, USART_STAT_RBNE | USART_STAT_PERR);
    assert(rx_events == 2U && !last_has_data && last_errors == USART_STAT_PERR);
    assert(mock_uart[1].dma_rx);

    for(i = 0U; i < DRV_UART_RX_DMA_BUFFER_SIZE / 2U; ++i) {
        bytes[i] = (uint8_t)(0x40U + i);
    }
    dma_receive(DRV_UART_TTL, bytes, DRV_UART_RX_DMA_BUFFER_SIZE / 2U);
    /* 回调模式不在 DMA 半区拆批，避免 Modbus 分帧器误判批次间隔。 */
    assert(rx_events == 2U);
    uart_irq(DRV_UART_TTL, USART_STAT_IDLEF);
    assert(rx_events == 2U + DRV_UART_RX_DMA_BUFFER_SIZE / 2U);
    assert(last_byte == bytes[DRV_UART_RX_DMA_BUFFER_SIZE / 2U - 1U]);

    mock_dma[DMA_CH4].flags |= DMA_FLAG_ERR;
    drv_uart_dma_rx_irq_handler(DRV_UART_TTL);
    assert(!last_has_data && last_errors == DRV_UART_ERROR_DMA);
    assert(mock_dma[DMA_CH4].enabled &&
           mock_dma[DMA_CH4].count == DRV_UART_RX_DMA_BUFFER_SIZE);

    /* 满 256 字节时即使写指针回到起点，也必须在全满中断中完整提交一圈。 */
    before = rx_events;
    for(i = 0U; i < sizeof(bytes); ++i) {
        bytes[i] = (uint8_t)(i * 13U);
    }
    dma_receive(DRV_UART_TTL, bytes, sizeof(bytes));
    assert(rx_events == before + sizeof(bytes));
    assert(last_byte == bytes[sizeof(bytes) - 1U]);

    /* 取消回调后，DMA 数据由空闲中断提交到软件环形缓冲区供主循环读取。 */
    assert(drv_uart_set_rx_hook(DRV_UART_TTL, NULL) == DRV_UART_OK);
    dma_receive(DRV_UART_TTL, (const uint8_t[]){0x11U, 0x22U, 0x33U}, 3U);
    assert(drv_uart_available(DRV_UART_TTL) == 0U);
    uart_irq(DRV_UART_TTL, USART_STAT_IDLEF);
    assert(drv_uart_available(DRV_UART_TTL) == 3U);
    assert(drv_uart_read(DRV_UART_TTL, received, sizeof(received)) == 3U);
    assert(!memcmp(received, (const uint8_t[]){0x11U, 0x22U, 0x33U}, 3U));

    /* DMA 发送错误必须结束忙状态，并进入统计，不能永久占住端口。 */
    assert(drv_uart_send(DRV_UART_TTL, bytes, 4U) == DRV_UART_OK);
    mock_dma[DMA_CH3].flags |= DMA_FLAG_ERR;
    drv_uart_dma_tx_irq_handler(DRV_UART_TTL);
    assert(!drv_uart_tx_busy(DRV_UART_TTL));
    assert(drv_uart_get_stats(DRV_UART_TTL, &stats) == DRV_UART_OK);
    assert(stats.rx_errors == 2U && stats.tx_errors == 1U);
    assert(mock_mask == 0U);

    puts("Real UART/RS485 DMA driver control-flow tests passed");
    return 0;
}

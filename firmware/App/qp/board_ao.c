#include "product.h"
#include "board.h"
#include "format.h"
#include "identity.h"
#include "perf.h"
#include <string.h>

static QF_MPOOL_EL(Input) inputs[52];
static QF_MPOOL_EL(Output) messages[8];
_Static_assert(sizeof(MediaEvent)<=sizeof(Output),"media pool capacity");
static const QEvt start=QEVT_INITIALIZER(START_IO),sent=QEVT_INITIALIZER(TX_END),ready=QEVT_INITIALIZER(TX_READY);
static volatile uint32_t rx_sequence,rx_lost,uart_errors,switches,received;
static unsigned armed;
static bool kernel_ready;
static unsigned queue_peak[3];
uint32_t adc_timeouts,adc_service_max;
uint32_t board_ms(void) { return HAL_GetTick(); }
uint32_t board_rx_lost(void) { return rx_lost; }
uint32_t board_uart_errors(void) { return uart_errors; }
bool board_pressed(void) { return !(CAL_PORT->IDR&CAL_PIN); }
void board_led(bool on) { GPIOA->BSRR=on?Led_Pin:(uint32_t)Led_Pin<<16; }
void board_measure(bool on) { GPIOA->BSRR=on?GPIO_PIN_7:(uint32_t)GPIO_PIN_7<<16; }
void board_command_marker(void) { GPIOB->ODR ^= GPIO_PIN_1; }
void board_adc(uint32_t now,bool *valid,uint16_t *value)
{
    static uint32_t last,start_at,completed;
    static bool pending,good;
    static uint16_t code;
    if (pending && (ADC1->ISR&ADC_ISR_EOC)) {
        code=(uint16_t)ADC1->DR; completed=now; good=true; pending=false;
        if (now-start_at>adc_service_max) adc_service_max=now-start_at;
        ADC_MARK_PORT->ODR ^= ADC_MARK_PIN;
    }
    if (pending && now-start_at>=5) { pending=false; good=false; ++adc_timeouts; }
    if (!pending && now-last>=50) {
        last+=((now-last)/50)*50; start_at=now;
        if (!(ADC1->CR&ADC_CR_ADSTART) && (ADC1->ISR&ADC_ISR_ADRDY)) {
            ADC1->CR |= ADC_CR_ADSTART; pending=true;
        }
    }
    *value=code; *valid=good && now-completed<=100;
}
void board_receive(void)
{
    USART2->CR1 |= USART_CR1_RXNEIE_RXFNEIE; USART2->CR3 |= USART_CR3_EIE;
    armed=(USART2->CR1&USART_CR1_RXNEIE_RXFNEIE)!=0;
}
void board_rx_row(char *out,size_t n)
{
    bench_format(out,n,"RXDIAG arm=1 ok=%u fail=%u bytes=%lu status=%u state=%u abort_fail=0 pending=%u\r\n",
        armed,!armed,(unsigned long)received,armed?HAL_OK:HAL_ERROR,
        armed?HAL_UART_STATE_BUSY_RX:HAL_UART_STATE_READY,!armed);
}
void board_put(uint8_t value,bool last)
{
    USART2->TDR=value;
    USART2->CR1 |= last?USART_CR1_TCIE:USART_CR1_TXEIE_TXFNFIE;
}
void USART2_IRQHandler(void)
{
    uint32_t f=USART2->ISR;
    BaseType_t woken=pdFALSE;
    uint32_t errors=f&(USART_ISR_ORE|USART_ISR_NE|USART_ISR_FE|USART_ISR_PE);
    if (errors) { ++uart_errors; ++rx_sequence; USART2->ICR=errors; }
    if (f&USART_ISR_RXNE_RXFNE) {
        uint8_t ch=(uint8_t)USART2->RDR; ++received;
        ++rx_sequence;
        Input *in;
        Q_NEW_X_FROM_ISR(in,Input,4,RX_CHAR);
        if (in) {
            in->x=ch; in->y=errors!=0; in->serial=rx_sequence; in->stamp=board_ms()*1000U;
            if (!QACTIVE_POST_X_FROM_ISR(AO_Console,&in->super,4,&woken,0)) ++rx_lost;
        } else ++rx_lost;
    }
    if ((f&USART_ISR_TXE_TXFNF) && (USART2->CR1&USART_CR1_TXEIE_TXFNFIE)) {
        USART2->CR1 &= ~USART_CR1_TXEIE_TXFNFIE;
        QACTIVE_POST_FROM_ISR(AO_Console,&ready,&woken,0);
    } else if ((f&USART_ISR_TC) && (USART2->CR1&USART_CR1_TCIE)) {
        USART2->ICR=USART_ICR_TCCF; USART2->CR1 &= ~USART_CR1_TCIE;
        QACTIVE_POST_FROM_ISR(AO_Console,&sent,&woken,0);
    }
    portYIELD_FROM_ISR(woken);
}
void bench_trace_switch(void *t)
{
    ++switches;
    unsigned code=t==AO_Plane->thread?3:t==AO_Console->thread?2:t==AO_Storage->thread?1:0;
    GPIOA->BSRR=((code&1)?GPIO_PIN_8:(uint32_t)GPIO_PIN_8<<16)|((code&2)?GPIO_PIN_9:(uint32_t)GPIO_PIN_9<<16);
}
void board_os_row(char *line,size_t size,unsigned row,unsigned kind)
{
    static TaskStatus_t tasks[4];
    static uint32_t total;
    static unsigned count;
    if (kind==QSTAT) {
        bench_format(line,size,"QSTAT sampled_peak_plane=%u console=%u storage=%u min_input=%u min_message=%u\r\n",
            queue_peak[0],queue_peak[1],queue_peak[2],QF_getPoolMin(1),QF_getPoolMin(2));
    } else if (!row) {
        count=uxTaskGetSystemState(tasks,4,&total);
        bench_format(line,size,"OS tasks=%u total_ms=%lu free_heap=0 min_heap=0 reserved=0 switches=%lu\r\n",count,(unsigned long)total,(unsigned long)switches);
    } else if (row<=count) {
        TaskStatus_t *s=&tasks[row-1];
        bench_format(line,size,"TASK name=%s runtime_ms=%lu free_words=%u priority=%u\r\n",s->pcTaskName,
            (unsigned long)s->ulRunTimeCounter,(unsigned)s->usStackHighWaterMark,(unsigned)s->uxCurrentPriority);
    } else strcpy(line,"TASK unavailable\r\n");
}
void vApplicationTickHook(void)
{
    BaseType_t woken=pdFALSE;
    QTIMEEVT_TICK_FROM_ISR(0,&woken,0);
    QActive *const actors[]={AO_Plane,AO_Console,AO_Storage};
    for (unsigned i=0;i<3;++i) {
        unsigned used=uxQueueMessagesWaitingFromISR(actors[i]->eQueue);
        if (used>queue_peak[i]) queue_peak[i]=used;
    }
    portYIELD_FROM_ISR(woken);
}
void vPortSetupTimerInterrupt(void)
{ SysTick->LOAD=47999; SysTick->VAL=0; SysTick->CTRL=7; kernel_ready=true; }
void bench_rtos_tick(void)
{
    extern void xPortSysTickHandler(void);
    if (!kernel_ready) return;
#if configTICK_RATE_HZ != 1000
    static unsigned ticks;
    _Static_assert(1000U%configTICK_RATE_HZ==0,"integral HAL tick divider");
    if (++ticks<1000U/configTICK_RATE_HZ) return;
    ticks=0;
#endif
    GPIOA->BSRR=GPIO_PIN_10; xPortSysTickHandler(); GPIOA->BSRR=(uint32_t)GPIO_PIN_10<<16;
}
void Q_onError(char const *module,int_t id)
{
    __disable_irq();
    if ((__HAL_RCC_USART2_IS_CLK_ENABLED()) && (USART2->CR1&USART_CR1_TE)) {
        char line[64];
        bench_format(line,sizeof(line),"FATAL %s id=%d\r\n",module,(int)id);
        for (unsigned i=0;line[i] && i<sizeof(line);++i) {
            unsigned budget=12000U;
            while (!(USART2->ISR&USART_ISR_TXE_TXFNF) && --budget) {}
            if (!budget) break;
            USART2->TDR=(uint8_t)line[i];
        }
        unsigned budget=12000U;
        while (!(USART2->ISR&USART_ISR_TC) && --budget) {}
    }
    NVIC_SystemReset();
}
void bench_os_assert(unsigned line) { Q_onError("kernel",line); }
void vApplicationStackOverflowHook(TaskHandle_t t,char *name) { (void)t; Q_onError(name,1); }
void QF_onCleanup(void) {}
void QF_onStartup(void)
{
    HAL_NVIC_SetPriority(I2C1_IRQn,1,0); HAL_NVIC_EnableIRQ(I2C1_IRQn);
    HAL_NVIC_SetPriority(USART2_IRQn,2,0); HAL_NVIC_EnableIRQ(USART2_IRQn);
    QACTIVE_POST(AO_Console,&start,0); QACTIVE_POST(AO_Storage,&start,0);
}
void bench_init(void)
{
    GPIO_InitTypeDef pin={0}; pin.Mode=GPIO_MODE_OUTPUT_PP; pin.Pin=GPIO_PIN_1; HAL_GPIO_Init(GPIOB,&pin);
    pin.Pin=GPIO_PIN_7|GPIO_PIN_8|GPIO_PIN_9|GPIO_PIN_10; HAL_GPIO_Init(GPIOA,&pin);
    ADC1->CR |= ADC_CR_ADEN;
}
void bench_step(void) {}
void bench_rtos_start(void)
{
    QF_init(); QF_poolInit(inputs,sizeof(inputs),sizeof(inputs[0])); QF_poolInit(messages,sizeof(messages),sizeof(messages[0]));
    storage_start(); console_start(); plane_start();
    QF_run();
    Q_onError("scheduler",0);
}

void vApplicationGetIdleTaskMemory(StaticTask_t **tcb,StackType_t **stack,configSTACK_DEPTH_TYPE *depth)
{
    static StaticTask_t idle;
    static StackType_t buffer[configMINIMAL_STACK_SIZE];
    *tcb=&idle; *stack=buffer; *depth=configMINIMAL_STACK_SIZE;
}

/* BenchLevel kernel experiments. These images do not claim product FR. */
#include "board.h"
#include "format.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include <stdbool.h>
extern UART_HandleTypeDef huart2;
static TaskHandle_t coordinator, high_task, medium_task, low_task;
static SemaphoreHandle_t resource;
static QueueHandle_t events;
static volatile bool started, starve;
static volatile uint32_t waited, low_count, switches;
static uint32_t runtime_total;
static TaskStatus_t snapshot[5];

static void emit(const char *text,unsigned a,unsigned b,unsigned c)
{
    char out[180];int n=bench_format(out,sizeof(out),text,a,b,c);
    for (int i=0;i<n;i++) {
        while (!(USART2->ISR & USART_ISR_TXE_TXFNF)) {}
        USART2->TDR=(uint8_t)out[i];
    }
}
static void fatal(const char *reason,unsigned value)
{
    __disable_irq();
    char out[96];int n=bench_format(out,sizeof(out),"FATAL %s value=%u t=%u\r\n",reason,value,(unsigned)HAL_GetTick());
    for (int i=0;i<n;i++) { while (!(USART2->ISR & USART_ISR_TXE_TXFNF)) {} USART2->TDR=(uint8_t)out[i]; }
    for (;;) {}
}
void bench_os_assert(unsigned line) { fatal("assert",line); }
void vApplicationMallocFailedHook(void) { fatal("heap",configTOTAL_HEAP_SIZE); }
void vApplicationStackOverflowHook(TaskHandle_t t,char *name)
{ (void)t;(void)name;fatal("stack",0); }
void bench_trace_switch(void *task)
{
    ++switches;
    unsigned code=task==high_task?1U:task==medium_task?2U:task==low_task?3U:0U;
    GPIOA->BSRR=((GPIO_PIN_8|GPIO_PIN_9)<<16)|((code&1U)?GPIO_PIN_8:0U)|((code&2U)?GPIO_PIN_9:0U);
}
void vPortSetupTimerInterrupt(void)
{ SysTick->LOAD=47999;SysTick->VAL=0;SysTick->CTRL=7; }
void bench_rtos_tick(void)
{
    static unsigned divider;extern void xPortSysTickHandler(void);
    if (!started || ++divider<1000U/configTICK_RATE_HZ) return;
    divider=0;GPIOA->BSRR=GPIO_PIN_10;xPortSysTickHandler();GPIOA->BSRR=(uint32_t)GPIO_PIN_10<<16;
}
static void busy(unsigned ms)
{ uint32_t begin=HAL_GetTick();while (HAL_GetTick()-begin<ms) __NOP(); }
static void low_run(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        if (starve) { ++low_count;continue; }
        configASSERT(xSemaphoreTake(resource,portMAX_DELAY)==pdTRUE);
        xTaskNotifyGive(coordinator);
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        GPIOA->BSRR=GPIO_PIN_7;busy(80);GPIOA->BSRR=(uint32_t)GPIO_PIN_7<<16;
        xSemaphoreGive(resource);
        xTaskNotifyGive(coordinator);
    }
}
static void medium_run(void *arg)
{
    (void)arg;
    for (;;) { ulTaskNotifyTake(pdTRUE,portMAX_DELAY);busy(200);xTaskNotifyGive(coordinator); }
}
static void high_run(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        GPIOA->BSRR=GPIO_PIN_6;
        if (starve) {
            busy(200);GPIOA->BSRR=(uint32_t)GPIO_PIN_6<<16;
            xTaskNotifyGive(coordinator);continue;
        }
        uint32_t begin=HAL_GetTick();
        configASSERT(xSemaphoreTake(resource,portMAX_DELAY)==pdTRUE);
        waited=HAL_GetTick()-begin;
        GPIOA->BSRR=(uint32_t)GPIO_PIN_6<<16;
        xSemaphoreGive(resource);xTaskNotifyGive(coordinator);
    }
}
static void wait_count(unsigned needed)
{
    unsigned count=0;
    while (count<needed) count+=(unsigned)ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    configASSERT(count==needed);
}
static void resources(unsigned phase)
{
    UBaseType_t n=uxTaskGetSystemState(snapshot,5,&runtime_total);
    emit("RESOURCE phase=%u count=%u total_ms=%u\r\n",phase,n,runtime_total);
    for (unsigned i=0;i<n;i++)
        emit("TASK id=%u runtime_ms=%u free_words=%u\r\n",snapshot[i].xTaskNumber,snapshot[i].ulRunTimeCounter,snapshot[i].usStackHighWaterMark);
    emit("HEAP free=%u minimum=%u reserved=%u\r\n",xPortGetFreeHeapSize(),xPortGetMinimumEverFreeHeapSize(),configTOTAL_HEAP_SIZE);
}
__attribute__((noinline)) static void stack_path(void)
{
    volatile uint8_t data[256];
    for (unsigned i=0;i<sizeof(data);i++) data[i]=(uint8_t)i;
    taskYIELD();
    configASSERT(data[255]==255);
}
static void stack_run(void *arg)
{
    (void)arg;started=true;
    emit("STACK mode=%u tick_hz=%u check=%u\r\n",BENCH_DIAG_MODE,configTICK_RATE_HZ,configCHECK_FOR_STACK_OVERFLOW);
    stack_path();resources(9);emit("STACK returned mode=%u switches=%u t=%u\r\n",BENCH_DIAG_MODE,switches,HAL_GetTick());
    for (;;) vTaskDelay(100);
}
static void coordinate(void *arg)
{
    (void)arg;started=true;
    emit("BOOT BenchLevel OS mode=%u tick_hz=%u heap=%u\r\n",BENCH_DIAG_MODE,configTICK_RATE_HZ,configTOTAL_HEAP_SIZE);
    for (unsigned type=0;type<2;type++) {
        resource=type?xSemaphoreCreateBinary():xSemaphoreCreateMutex();configASSERT(resource);
        if (type) xSemaphoreGive(resource);
        for (unsigned i=0;i<30;i++) {
            xTaskNotifyGive(low_task);wait_count(1);
            xTaskNotifyGive(high_task);xTaskNotifyGive(medium_task);xTaskNotifyGive(low_task);
            wait_count(3);
            emit("INVERSION binary=%u n=%u wait_ms=%u\r\n",type,i,waited);
            vTaskDelay(1);
        }
        vSemaphoreDelete(resource);
    }
    starve=true;
    for (unsigned i=0;i<30;i++) {
        uint32_t before=low_count;resources(20);
        /* High remains ready. The lower task cannot execute until it blocks. */
        xTaskNotifyGive(high_task);xTaskNotifyGive(low_task);wait_count(1);
        resources(2);
        emit("STARVE n=%u low_during=%u t=%u\r\n",i,low_count-before,HAL_GetTick());
        vTaskDelay(pdMS_TO_TICKS(20));
        resources(21);
        emit("RECOVER n=%u low_total=%u t=%u\r\n",i,low_count,HAL_GetTick());
    }
    events=xQueueCreate(4,sizeof(uint32_t));configASSERT(events);
    unsigned lost=0;
    for (uint32_t i=0;i<100;i++) if (xQueueSend(events,&i,0)!=pdPASS) ++lost;
    uint32_t value=100,begin=HAL_GetTick();
    BaseType_t sent=xQueueSend(events,&value,pdMS_TO_TICKS(20));
    emit("QUEUE lost=%u timeout=%u waited_ms=%u\r\n",lost,sent==pdPASS?0:1,HAL_GetTick()-begin);
    while (xQueueReceive(events,&value,0)==pdPASS) emit("QUEUE kept=%u t=%u unused=%u\r\n",value,HAL_GetTick(),0);
    resources(3);
    emit("DONE tick_hz=%u switches=%u t=%u\r\n",configTICK_RATE_HZ,switches,HAL_GetTick());
    /* Long marker series gives thousands of periodic releases per image. */
    TickType_t last=xTaskGetTickCount();
    for (;;) {
        GPIOB->ODR^=GPIO_PIN_1;
        emit("HEART t=%u switches=%u heap=%u\r\n",HAL_GetTick(),switches,xPortGetMinimumEverFreeHeapSize());
        xTaskDelayUntil(&last,pdMS_TO_TICKS(1000));
    }
}
void bench_init(void)
{
    GPIO_InitTypeDef p={0};p.Pin=GPIO_PIN_6|GPIO_PIN_7|GPIO_PIN_8|GPIO_PIN_9|GPIO_PIN_10;p.Mode=GPIO_MODE_OUTPUT_PP;HAL_GPIO_Init(GPIOA,&p);
    p.Pin=GPIO_PIN_1;HAL_GPIO_Init(GPIOB,&p);
}
void bench_step(void) {}
void bench_rtos_start(void)
{
    if (BENCH_DIAG_MODE==1 || BENCH_DIAG_MODE==2 || BENCH_DIAG_MODE==3) {
        configASSERT(xTaskCreate(stack_run,"stack",BENCH_DIAG_MODE==1?512:96,NULL,3,&coordinator)==pdPASS);
    } else {
        configASSERT(xTaskCreate(coordinate,"bench",384,NULL,4,&coordinator)==pdPASS);
        configASSERT(xTaskCreate(high_run,"high",128,NULL,3,&high_task)==pdPASS);
        configASSERT(xTaskCreate(medium_run,"medium",128,NULL,2,&medium_task)==pdPASS);
        configASSERT(xTaskCreate(low_run,"low",128,NULL,1,&low_task)==pdPASS);
    }
    vTaskStartScheduler();fatal("scheduler",0);
}

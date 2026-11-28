/* The original adapter remains the super-loop build. Its bounded operations,
 * command grammar and log fields are reused by three RTOS owners here. */
#define bench_step bench_superloop_unused
#include "platform.c"
#undef bench_step
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

static SemaphoreHandle_t state_lock, media_lock;
static TaskHandle_t control_task, console_task, storage_task;
static volatile bool os_started;
static uint32_t trace_count;
static TaskStatus_t task_snapshot[4];
static uint32_t runtime_total;

static void fatal(const char *reason, unsigned value)
{
    __disable_irq();
    char out[96];
    int n=bench_format(out,sizeof(out),"FATAL reason=%s value=%u t=%lu\r\n",reason,value,(unsigned long)HAL_GetTick());
    for (int i=0;i<n;i++) {
        while (!(USART2->ISR & USART_ISR_TXE_TXFNF)) {}
        USART2->TDR=(uint8_t)out[i];
    }
    for (;;) {}
}
void bench_os_assert(unsigned value) { fatal("assert",value); }
void vApplicationMallocFailedHook(void) { fatal("heap",configTOTAL_HEAP_SIZE); }
void vApplicationStackOverflowHook(TaskHandle_t task,char *name)
{ (void)task;(void)name;fatal("stack",0); }
void bench_trace_switch(void *task)
{
    ++trace_count;
    /* Two-bit task category; transitions independently captured in VCD. */
    uint32_t category=task==control_task?1U:task==console_task?2U:task==storage_task?3U:0U;
    GPIOA->BSRR=((GPIO_PIN_8|GPIO_PIN_9)<<16) |
        ((category&1U)?GPIO_PIN_8:0U) | ((category&2U)?GPIO_PIN_9:0U);
}
void vPortSetupTimerInterrupt(void)
{
    /* One physical 1 kHz SysTick supplies HAL time. The RTOS consumes each
       tick or every tenth tick. HAL timeouts keep their millisecond units. */
    SysTick->LOAD=48000U-1U;SysTick->VAL=0;
    SysTick->CTRL=SysTick_CTRL_CLKSOURCE_Msk|SysTick_CTRL_TICKINT_Msk|SysTick_CTRL_ENABLE_Msk;
}
void bench_rtos_tick(void)
{
    static unsigned divider;
    extern void xPortSysTickHandler(void);
    if (!os_started) return;
    if (++divider<1000U/configTICK_RATE_HZ) return;
    divider=0;
    GPIOA->BSRR=GPIO_PIN_10;
    xPortSysTickHandler();
    GPIOA->BSRR=(uint32_t)GPIO_PIN_10<<16;
}
static void take(SemaphoreHandle_t lock)
{ configASSERT(xSemaphoreTake(lock,portMAX_DELAY)==pdTRUE); }
static void control_run(void *arg)
{
    (void)arg;os_started=true;TickType_t last=xTaskGetTickCount();
    for (;;) {
        take(state_lock);
        uint32_t now=HAL_GetTick(),t=bench_us();
        GPIOA->BSRR=GPIO_PIN_7;
        adc_step(now);bench_timing_add(&timing[1],bench_us()-t);t=bench_us();
        controller_step(&controller,now,HAL_GPIO_ReadPin(CAL_PORT,CAL_PIN)==GPIO_PIN_RESET,adc_valid,adc_value,0);
        bench_timing_add(&timing[0],bench_us()-t);
        if (controller.level.state==LEVEL_OK && !controller.level.candidate_set) {
            if (!stable_tracking) { stable_since=now;stable_tracking=true; }
        } else stable_tracking=false;
        if (controller.level.samples!=previous_sequence) {
            uint32_t stamp=bench_us();
            if (previous_sample) {
                uint32_t dt=stamp-previous_sample;bench_timing_add(&sample_intervals,dt);
                int32_t jitter=(int32_t)dt-(int32_t)controller.sample_period*1000;
                if (jitter<sample_jitter_min) sample_jitter_min=jitter;
                if (jitter>sample_jitter_max) sample_jitter_max=jitter;
            }
            previous_sample=stamp;previous_sequence=controller.level.samples;
        }
        HAL_GPIO_WritePin(Led_GPIO_Port,Led_Pin,level_led(&controller.level,now)?GPIO_PIN_SET:GPIO_PIN_RESET);
        GPIOA->BSRR=(uint32_t)GPIO_PIN_7<<16;
        xSemaphoreGive(state_lock);
        xTaskDelayUntil(&last,1);
    }
}
static void console_run(void *arg)
{
    (void)arg;TickType_t last=xTaskGetTickCount();unsigned os_row=0;
    for (;;) {
        /* Fixed order: state, then media. Storage never takes state. */
        take(state_lock);take(media_lock);
        uint32_t now=HAL_GetTick();
        if (rx_rearm && bench_rx_retry_due(now,rx_last_attempt)) {
            uint32_t mask=__get_PRIMASK();__disable_irq();rx_last_attempt=now;
            if (HAL_UART_AbortReceive(&huart2)==HAL_OK) bench_rx_start(uart_arm_rx,&huart2,&rx_rearm);
            else ++rx_diag.abort_fail;
            __set_PRIMASK(mask);
        }
        command_step(now);
        if (!tx_busy) {
            if (response_pending) { memcpy(line,response,strlen(response)+1U);response_pending=false;send_line(); }
            else if (stats_pending) {
                stats_line(now);send_line();
                if (!stats_pending) { os_row=1; }
            } else if (os_row) {
                if (os_row==1) {
                    UBaseType_t count=uxTaskGetSystemState(task_snapshot,4,&runtime_total);
                    (void)bench_format(line,sizeof(line),"OS tasks=%u total_ms=%lu free_heap=%u min_heap=%u reserved=%u switches=%lu\r\n",
                        (unsigned)count,(unsigned long)runtime_total,(unsigned)xPortGetFreeHeapSize(),
                        (unsigned)xPortGetMinimumEverFreeHeapSize(),configTOTAL_HEAP_SIZE,(unsigned long)trace_count);
                } else {
                    TaskStatus_t *s=&task_snapshot[os_row-2];
                    (void)bench_format(line,sizeof(line),"TASK name=%s runtime_ms=%lu free_words=%u priority=%u\r\n",
                        s->pcTaskName,(unsigned long)s->ulRunTimeCounter,(unsigned)s->usStackHighWaterMark,(unsigned)s->uxCurrentPriority);
                }
                if (++os_row>5) os_row=0;
                send_line();
            } else if (now-last_log>=500U || last_state!=controller.level.state) {
                status_line(now);send_line();last_log=now;last_state=controller.level.state;
            }
        }
        xSemaphoreGive(media_lock);xSemaphoreGive(state_lock);
        xTaskDelayUntil(&last,1);
    }
}
static void storage_run(void *arg)
{
    (void)arg;
    for (;;) {
        take(media_lock);
        if (store.phase==CAL_ERASE || store.phase==CAL_PROGRAM || store.phase==CAL_VERIFY) {
            GPIOA->BSRR=GPIO_PIN_6;
            uint32_t t=bench_us();calibration_write_step(&store);bench_timing_add(&timing[3],bench_us()-t);
            GPIOA->BSRR=(uint32_t)GPIO_PIN_6<<16;
        }
        xSemaphoreGive(media_lock);vTaskDelay(1);
    }
}
void bench_rtos_start(void)
{
    Bus bus={NULL,read_start,write_start,bus_poll,bus_cancel};
    uint32_t now=HAL_GetTick();controller_init(&controller,bus,now);
    running=true;last_adc_start=now-50U;last_log=now;
    GPIO_InitTypeDef pins={0};pins.Pin=GPIO_PIN_8|GPIO_PIN_9|GPIO_PIN_10;pins.Mode=GPIO_MODE_OUTPUT_PP;
    HAL_GPIO_Init(GPIOA,&pins);
    state_lock=xSemaphoreCreateMutex();media_lock=xSemaphoreCreateMutex();configASSERT(state_lock && media_lock);
    configASSERT(xTaskCreate(control_run,"plane",256,NULL,3,&control_task)==pdPASS);
    configASSERT(xTaskCreate(console_run,"console",320,NULL,2,&console_task)==pdPASS);
    configASSERT(xTaskCreate(storage_run,"storage",160,NULL,1,&storage_task)==pdPASS);
    (void)bench_format(line,sizeof(line),"BOOT BenchLevel git=%s source=%s clock=HAL_TICK_1ms HCLK=48000000 nv=%u\r\n",
        BENCH_GIT_ID,BENCH_SOURCE_ID,(unsigned)store.available);send_line();
    vTaskStartScheduler();fatal("scheduler",0);
}

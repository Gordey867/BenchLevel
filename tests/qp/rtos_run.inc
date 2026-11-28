static const struct {unsigned at; char const *text;} script[]={
    {100,"STATUS\n"},{300,"CAL\n"},{1750,"SAVE\n"},{1850,"EXPORT\n"},{2000,"TASKS\n"},{2100,"PROBE\n"},{3300,"STATUS\n"}
};
static bool completed;
uint32_t HAL_GetTick(void) { return now; }
void bench_trace_switch(void *task) { (void)task; }
void bench_os_assert(unsigned line) { Q_onError("kernel",line); }
void vApplicationStackOverflowHook(TaskHandle_t task,char *name) { (void)task; Q_onError(name,0); }
void vApplicationGetIdleTaskMemory(StaticTask_t **tcb,StackType_t **stack,configSTACK_DEPTH_TYPE *sz)
{
    static StaticTask_t idle; static StackType_t buffer[configMINIMAL_STACK_SIZE];
    *tcb=&idle; *stack=buffer; *sz=configMINIMAL_STACK_SIZE;
}
void QF_onCleanup(void) {}
void QF_onStartup(void)
{
    static QEvt const start=QEVT_INITIALIZER(START_IO);
    QACTIVE_POST(AO_Console,&start,0); QACTIVE_POST(AO_Storage,&start,0);
}
void vApplicationTickHook(void)
{
    static unsigned step=0;
    BaseType_t woken=pdFALSE;
    ++now; QTIMEEVT_TICK_FROM_ISR(0,&woken,0);
    if (step<Q_DIM(script) && now==script[step].at) {
        for (const char *p=script[step++].text;*p;++p) {
            Input *in; Q_NEW_X_FROM_ISR(in,Input,4,RX_CHAR);
            assert(in);
            in->serial=++sequence; in->x=*p; in->y=0; in->stamp=now*1000U;
            assert(QACTIVE_POST_X_FROM_ISR(AO_Console,&in->super,4,&woken,0));
        }
    }
    if (now>=3500) completed=true;
    (void)woken; /* POSIX tick handler schedules after the hook. */
}
void vApplicationIdleHook(void)
{
    if (!completed) return;
    assert(strstr(transcript,"BOOT BenchLevel") && strstr(transcript,"NV available=1 seq=1"));
    assert(strstr(transcript,"state=LEVEL") && strstr(transcript,"err=NACK"));
    const char *fault_line=strstr(transcript,"err=NACK");
    assert(strstr(fault_line,"id=68 state=UNCAL"));
    assert(strstr(transcript,"TASK name=Plane priority=3") && strstr(transcript,"TASK name=Console priority=2"));
    assert(strstr(transcript,"TASK name=Storage priority=1") && strstr(transcript,"TASK name=IDLE priority=0"));
    puts(transcript);
    printf("PASS QP/C FreeRTOS port + Kernel V11.1.0 POSIX; 4 named tasks, %u host RTOS ticks\n",now);
    fflush(stdout); _Exit(0);
}
int main(void)
{
    memset(flash,0xff,sizeof(flash)); QF_init();
    QF_poolInit(small,sizeof(small),sizeof(small[0])); QF_poolInit(large,sizeof(large),sizeof(large[0]));
    storage_start(); console_start(); plane_start();
    return QF_run();
}

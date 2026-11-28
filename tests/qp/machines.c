#include "product.h"
#include "perf.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static volatile uint32_t now;
static uint32_t sequence;
static bool fault,pressed;
static int16_t accel[3]={0,0,16384};
static uint8_t flash[4096];
static char transcript[60000];
static unsigned offset;
static QF_MPOOL_EL(Input) small[52];
static QF_MPOOL_EL(Output) large[8];
uint32_t erase_attempts,erase_checked,erase_bad=UINT32_MAX,adc_timeouts,adc_service_max;
uint32_t board_ms(void) { return now; }
uint32_t board_rx_lost(void) { return 0; }
uint32_t board_uart_errors(void) { return 0; }
#ifndef BENCH_RTOS_HOST
uint32_t bench_stack_used(void) { return 0; }
void board_os_row(char *out,size_t n,unsigned row,unsigned kind) { snprintf(out,n,"host-os kind=%u row=%u\r\n",kind,row); }
#else
uint32_t bench_stack_used(void) {return 0;}
void board_os_row(char *out,size_t n,unsigned row,unsigned kind)
{
    static TaskStatus_t t[4];
    static configRUN_TIME_COUNTER_TYPE total;
    if (!row) {
        unsigned count=uxTaskGetSystemState(t,4,&total);
        assert(count==4);
        snprintf(out,n,"OS count=%u\r\n",count);
    } else {
        assert(row<=4);
        snprintf(out,n,"TASK name=%s priority=%lu\r\n",t[row-1].pcTaskName,(unsigned long)t[row-1].uxCurrentPriority);
    }
    (void)kind;
}
#endif
void bench_timing_add(BenchTiming *t,uint32_t value)
{
    if (!t->count || value<t->minimum) t->minimum=value;
    if (value>t->maximum) t->maximum=value;
    ++t->count; t->total+=value;
}
void board_receive(void) {}
void board_rx_row(char *out,size_t n) { snprintf(out,n,"RXDIAG bytes=%u (host)\r\n",sequence); }
void board_led(bool on) { (void)on; }
void board_measure(bool on) { (void)on; }
void board_command_marker(void) {}
void board_bus_service(void) {}
bool board_pressed(void) { return pressed; }
void board_adc(uint32_t tick,bool *valid,uint16_t *value) { (void)tick; *valid=true; *value=0; }
void board_put(uint8_t value,bool last)
{
    assert(offset+1<sizeof(transcript));
    transcript[offset++]=(char)value; transcript[offset]=0;
    static const QEvt done=QEVT_INITIALIZER(TX_END),ready=QEVT_INITIALIZER(TX_READY);
    QACTIVE_POST(AO_Console,last?&done:&ready,0);
}
static BusResult read_reg(void *ctx,uint8_t addr,uint8_t reg,uint8_t *b,size_t n)
{
    (void)ctx;
    if (fault || addr!=0x68) return BUS_NACK;
    memset(b,0,n);
    if (reg==0x75) b[0]=0x68;
    if (reg==0x3b) for (unsigned i=0;i<3;++i) {
        b[2*i]=(uint16_t)accel[i]>>8; b[2*i+1]=(uint8_t)accel[i];
    }
    return BUS_PENDING;
}
static BusResult write_reg(void *ctx,uint8_t a,uint8_t r,uint8_t d)
{ (void)ctx; (void)a; (void)r; (void)d; return fault?BUS_NACK:BUS_PENDING; }
static BusResult poll_bus(void *ctx) { (void)ctx; return fault?BUS_NACK:BUS_OK; }
static void cancel(void *ctx) { (void)ctx; }
Bus board_bus(void) { return (Bus){0,read_reg,write_reg,poll_bus,cancel}; }
static void read_media(void *ctx,uint32_t off,void *out,uint32_t len) { (void)ctx; assert(off+len<=sizeof(flash)); memcpy(out,flash+off,len); }
static bool erase(void *ctx,unsigned page) { (void)ctx; assert(page<2); memset(flash+page*2048,0xff,2048); return true; }
static bool program(void *ctx,uint32_t off,uint8_t const b[8]) { (void)ctx; assert(off+8<=4096); for(unsigned i=0;i<8;++i) flash[off+i]&=b[i]; return true; }
CalibrationMedia board_media(void) { return (CalibrationMedia){0,read_media,erase,program}; }
bool board_media_step(CalibrationStore *s) { calibration_write_step(s); return s->phase==CAL_IDLE || s->phase==CAL_FAILED; }
void Q_onError(char const *s,int_t id) { fprintf(stderr,"QP contract %s %d\n",s,id); abort(); }
#ifdef BENCH_RTOS_HOST
#include "rtos_run.inc"
#else
void QF_onStartup(void) {}
void QF_onCleanup(void) {}
void QF_onClockTick(void) {}
static void drain(void)
{
    unsigned budget=12000;
    for (;;) {
        QActive *const actors[]={AO_Plane,AO_Console,AO_Storage};
        unsigned i;
        for (i=0;i<3;++i) if (actors[i]->eQueue.frontEvt.e) break;
        if (i==3) return;
        assert(budget--);
        QActive *a=actors[i];
        QEvt const *e=QActive_get_(a);
        QASM_DISPATCH(a,e,a->prio); QF_gc(e);
    }
}
static void advance(unsigned ticks)
{
    while (ticks--) { ++now; QTIMEEVT_TICK_X(0,0); drain(); }
}
static unsigned issue(char const *s)
{
    unsigned begin=offset;
    do {
        Input *in=Q_NEW(Input,RX_CHAR); in->serial=++sequence; in->stamp=now*1000;
        in->x=*s?(uint8_t)*s:'\n'; in->y=0;
        QACTIVE_POST(AO_Console,&in->super,0); drain();
    } while (*s++);
    return begin;
}
static void expect(unsigned from,char const *needle)
{
    if (!strstr(transcript+from,needle)) { fprintf(stderr,"Missing %s from %u, saw %s\n",needle,from,transcript+from); abort(); }
}
#include "pressure.inc"
int main(void)
{
    memset(flash,0xff,sizeof(flash)); QF_init();
    QF_poolInit(small,sizeof(small),sizeof(small[0])); QF_poolInit(large,sizeof(large),sizeof(large[0]));
    storage_start(); console_start(); plane_start();
    static QEvt const start=QEVT_INITIALIZER(START_IO);
    QACTIVE_POST(AO_Console,&start,0); QACTIVE_POST(AO_Storage,&start,0); drain();
    expect(0,"BOOT BenchLevel");
    advance(400); expect(issue("STATUS"),"id=68 state=UNCAL");
    expect(issue("SAVE"),"cmd=4 ok=0");
    expect(issue("CAL"),"cmd=3 ok=1"); advance(1150);
    expect(issue("STATUS"),"state=LEVEL"); advance(350);
    expect(issue("LIMIT 1300 3700"),"cmd=7 ok=1");
    size_t adjacent_stats=issue("STATS");
    expect(adjacent_stats,"cmd=2 ok=1");
    expect(adjacent_stats,"OWNER resource=flash");
    expect(issue("STATUS"),"limx=1300 limy=3700");
    expect(issue("SAVE"),"cmd=4 ok=1");
    expect(issue("LOAD"),"cmd=5 ok=0");
    advance(12); expect(issue("EXPORT"),"NV available=1 seq=1 valid=1");
    expect(issue("LOAD"),"cmd=5 ok=1"); expect(issue("STATUS"),"state=UNCAL");
    advance(400); expect(issue("STATUS"),"state=LEVEL");
    accel[0]=8192; accel[2]=14189; advance(1000); expect(issue("STATUS"),"state=TILT");
    expect(issue("POT"),"cmd=6 ok=1"); advance(1); expect(issue("STATUS"),"limx=500 limy=500");
    expect(issue("PERIOD 10"),"cmd=9 ok=1");
    expect(issue("PERIOD 1"),"BAD hex=");
    ++sequence; expect(issue("CAL"),"BAD hex=");
    unsigned stats_start=issue("STATS");
    expect(stats_start,"cmd=2 ok=1"); expect(stats_start,"COUNTERS loop_skip="); expect(issue("RESET"),"cmd=11 ok=1");
    expect(issue("TASKS"),"host-os"); expect(issue("QSTAT"),"host-os"); expect(issue("STACK"),"host-os");
    expect(issue("VERSION"),"VERSION git=");
    expect(issue("PROBE"),"cmd=8 ok=1"); advance(50); expect(issue("STATUS"),"state=ERROR");
    advance(1300); expect(issue("STATUS"),"state=UNCAL");
    fault=true; advance(300); expect(issue("STATUS"),"state=ERROR");
    fault=false; advance(1350); expect(issue("STATUS"),"state=UNCAL");
    pressed=true; advance(15); pressed=false; advance(35); expect(issue("STATUS"),"state=UNCAL");
    pressed=true; advance(45); pressed=false; advance(35); expect(issue("STATUS"),"state=CAL");
    advance(1250); expect(issue("STATUS"),"state=LEVEL");
    pressure();
    assert(QF_getPoolFree(1)==Q_DIM(small) && QF_getPoolFree(2)==Q_DIM(large));
    fputs(transcript,stdout);
    printf("PASS BenchLevel three AO host integration, virtual_ms=%u input_min=%u message_min=%u\n",now,QF_getPoolMin(1),QF_getPoolMin(2));
}

#endif

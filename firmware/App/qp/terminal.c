#include "product.h"
#include "format.h"
#include "perf.h"
#include "identity.h"
#include <string.h>

typedef struct {
    uint32_t number, stamp;
    uint16_t command,x,y;
    char bad[48];
    uint8_t bad_len;
} Line;
typedef struct {
    QActive super;
    Console parser;
    Line pending[8], current;
    unsigned head,count,tx_index;
    uint32_t byte_sequence,commands,tx_lost,acted;
    bool outstanding,answered,event_due,polling_row;
    unsigned row,rows;
    char response[244],telemetry[244],tx[244];
} Terminal;
static Terminal terminal;
QActive *const AO_Console=&terminal.super;
static QState available(Terminal *me,QEvt const *e);
static QState sending(Terminal *me,QEvt const *e);

static void receive(Terminal *me,Input const *byte)
{
    if (byte->serial!=me->byte_sequence+1U || byte->y || byte->x==0) {
        me->parser.used=0;
        me->parser.discard=true;
    }
    me->byte_sequence=byte->serial;
    bool discarded=me->parser.discard;
    unsigned cmd=console_feed(&me->parser,(char)byte->x);
    if (!cmd) return;
    if (cmd==CMD_BAD && !discarded) {
        static const char *const names[]={"TASKS","STACK","QSTAT"};
        for (unsigned i=0;i<Q_DIM(names);++i) {
            if (!strcmp(me->parser.text,names[i])) { cmd=TASKS+i; --me->parser.invalid; break; }
        }
    }
    ++me->commands;
    if (me->count==Q_DIM(me->pending)) { ++me->tx_lost; return; }
    Line *r=&me->pending[(me->head+me->count)%Q_DIM(me->pending)];
    r->command=cmd; r->number=me->commands; r->stamp=byte->stamp;
    r->x=me->parser.x; r->y=me->parser.y;
    if (cmd==CMD_BAD) {
        r->bad_len=me->parser.last_length;
        memcpy(r->bad,me->parser.text,r->bad_len);
    }
    ++me->count;
}
static void ask_plane(Terminal *me,bool stats)
{
    Input *request=Q_NEW(Input,stats?STATS_ROW:COMMAND);
    request->serial=me->current.number; request->stamp=me->current.stamp;
    request->command=me->current.command;
    request->x=stats?me->row:me->current.x;
    request->y=me->current.y;
    me->outstanding=true; me->polling_row=stats;
    QACTIVE_POST(AO_Plane,&request->super,0);
}
static void start_command(Terminal *me)
{
    me->current=me->pending[me->head];
    me->head=(me->head+1)%Q_DIM(me->pending); --me->count;
    Line const *r=&me->current;
    me->row=me->rows=0;
    if (r->command==CMD_STATS) me->rows=18;
    if (r->command==TASKS || r->command==STACK) me->rows=5;
    if (r->command==QSTAT) me->rows=1;
    if (r->command==CMD_BAD) {
        static char const hex[]="0123456789ABCDEF";
        unsigned n=8; memcpy(me->response,"BAD hex=",8);
        for (unsigned i=0;i<r->bad_len;++i) {
            uint8_t c=(uint8_t)r->bad[i];
            me->response[n++]=hex[c>>4]; me->response[n++]=hex[c&15];
        }
        memcpy(me->response+n,"\r\n",3);
    } else if (r->command==CMD_VERSION) {
        strcpy(me->response,"VERSION git=" BENCH_HEAD " source=" BENCH_SOURCE "\r\n");
    } else if (r->command<TASKS) { ask_plane(me,false); return; }
    me->acted=board_ms()*1000U; board_command_marker();
    me->event_due=true; me->answered=true;
}
static void accept(Terminal *me,Output const *out)
{
    if (!out->serial) {
        if (me->telemetry[0]) ++me->tx_lost;
        strcpy(me->telemetry,out->text);
    } else if (me->outstanding && out->serial==me->current.number) {
        strcpy(me->response,out->text);
        if (!me->polling_row) {
            me->event_due=true;
            me->acted=out->acted;
        } else ++me->row;
        me->outstanding=false; me->answered=true;
    }
}
static void transmit_byte(Terminal *me)
{
    uint8_t value=(uint8_t)me->tx[me->tx_index++];
    board_put(value,me->tx[me->tx_index]==0);
}
static bool next_line(Terminal *me)
{
    if (me->outstanding) return false;
    if (me->answered && me->row==me->rows && !me->response[0] && !me->event_due) me->answered=false;
    if (!me->answered && me->count) start_command(me);
    if (me->outstanding) return false;
    if (me->response[0]) {
        strcpy(me->tx,me->response); me->response[0]=0;
    } else if (me->event_due) {
        bench_format(me->tx,sizeof(me->tx),"EVT n=%lu rx_us=%lu act_us=%lu resolution_us=1000\r\n",
            (unsigned long)me->current.number,(unsigned long)me->current.stamp,(unsigned long)me->acted);
        me->event_due=false;
    } else if (me->row<me->rows) {
        unsigned row=me->row;
        if (me->current.command==CMD_STATS && (row<=8 || row==11 || row==17)) { ask_plane(me,true); return false; }
        if (me->current.command==CMD_STATS && row==9) {
            bench_format(me->tx,sizeof(me->tx),"RESOURCE t_ms=%lu load_permille=unavailable stack=%lu heap=0 rx_lost=%lu uart_errors=%lu invalid=%lu commands=%lu tx_lost=%lu\r\n",
                (unsigned long)board_ms(),(unsigned long)bench_stack_used(),(unsigned long)board_rx_lost(),(unsigned long)board_uart_errors(),
                (unsigned long)me->parser.invalid,(unsigned long)me->commands,(unsigned long)me->tx_lost);
        } else if (me->current.command==CMD_STATS && row==10) {
            board_rx_row(me->tx,sizeof(me->tx));
        } else board_os_row(me->tx,sizeof(me->tx),me->current.command==CMD_STATS?row-12:row,me->current.command);
        ++me->row;
    } else if (me->telemetry[0]) {
        strcpy(me->tx,me->telemetry); me->telemetry[0]=0;
    } else return false;
    me->tx_index=0; transmit_byte(me);
    return true;
}
static QState initial(Terminal *me,QEvt const *e)
{
    (void)e;
    return Q_TRAN(&available);
}
static QState available(Terminal *me,QEvt const *e)
{
    if (e->sig==START_IO) board_receive();
    else if (e->sig==RX_CHAR) receive(me,(Input const *)e);
    else if (e->sig==REPORT) accept(me,(Output const *)e);
    else return Q_SUPER(&QHsm_top);
    if (next_line(me)) return Q_TRAN(&sending);
    return Q_HANDLED();
}
static QState sending(Terminal *me,QEvt const *e)
{
    if (e->sig==RX_CHAR) receive(me,(Input const *)e);
    else if (e->sig==REPORT) accept(me,(Output const *)e);
    else if (e->sig==TX_READY) transmit_byte(me);
    else if (e->sig==TX_END) {
        if (!next_line(me)) return Q_TRAN(&available);
    } else return Q_SUPER(&QHsm_top);
    return Q_HANDLED();
}
void console_start(void)
{
    static QEvtPtr queue[48];
    BENCH_STACK(stack,240);
    QActive_ctor(AO_Console,Q_STATE_CAST(&initial));
    BENCH_NAME(AO_Console,"Console");
    QActive_start(AO_Console,QF_prioSpec(2,2),queue,Q_DIM(queue),BENCH_STACK_ARGS(stack),0);
}

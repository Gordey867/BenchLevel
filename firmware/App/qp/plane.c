#include "product.h"
#include "format.h"
#include "perf.h"
#include "identity.h"
#include <string.h>

typedef struct {
    QActive super;
    QTimeEvt tick;
    Controller control;
    uint32_t stable_since, last_log, previous_sample, previous_tick;
    uint32_t missed, late, commands, media_seq, media_phase, owner_wait_max,owner_requests;
    int32_t jitter_min, jitter_max;
    BenchTiming intervals, timing[8];
    uint32_t telemetry_dropped;
    bool tracking,boot_reported;
    LevelState reported;
} Plane;
static Plane plane;
QActive *const AO_Plane = &plane.super;
static QState operating(Plane *me, QEvt const *e);
static QState measuring(Plane *me, QEvt const *e);
static QState degraded(Plane *me, QEvt const *e);

void output_send(Output *out) { QACTIVE_POST(AO_Console,&out->super,0); }
static Output *reply(uint32_t serial,uint32_t stamp)
{
    Output *out=Q_NEW(Output,REPORT);
    out->serial=serial;
    out->stamp=stamp;
    out->acted=board_ms()*1000U;
    out->text[0]=0;
    return out;
}
static void status(Plane *me, Output *out,uint32_t now)
{
    Controller const *c=&me->control;
    Level const *l=&c->level;
    bench_format(out->text,sizeof(out->text),"t=%lu id=%02X state=%s x=%ld y=%ld limx=%u limy=%u angle=%lu adc=%u adc_ok=%u seq=%lu err=%s errors=%lu nv=%lu phase=%u\r\n",
        (unsigned long)now,c->mpu.id,level_name(l->state),(long)l->axis_mdeg[0],(long)l->axis_mdeg[1],
        l->axis_limit[0],l->axis_limit[1],(unsigned long)l->angle_mdeg,l->adc,(unsigned)l->adc_valid,
        (unsigned long)l->samples,mpu_error_name(c->mpu.error),(unsigned long)c->errors,(unsigned long)me->media_seq,(unsigned)me->media_phase);
}
static void service(Plane *me)
{
    uint32_t now=board_ms(), before=me->control.level.samples;
    bool valid;
    uint16_t value;
    board_measure(true);
    if (me->previous_tick && now-me->previous_tick>1) me->missed+=now-me->previous_tick-1;
    me->previous_tick=now;
    board_adc(now,&valid,&value);
    ++me->timing[1].count;
    controller_step(&me->control,now,board_pressed(),valid,value,0);
    ++me->timing[0].count;
    Level *l=&me->control.level;
    if (l->state==LEVEL_OK && !l->candidate_set) {
        if (!me->tracking) me->stable_since=now;
        me->tracking=true;
    } else me->tracking=false;
    if (l->samples!=before) {
        if (me->previous_sample) {
            uint32_t dt=(now-me->previous_sample)*1000U;
            bench_timing_add(&me->intervals,dt);
            int32_t jitter=(int32_t)dt-1000*(int32_t)me->control.sample_period;
            if (jitter<me->jitter_min) me->jitter_min=jitter;
            if (jitter>me->jitter_max) me->jitter_max=jitter;
        }
        me->previous_sample=now;
    }
    board_led(level_led(l,now));
    if (now-me->last_log>=500U || me->reported!=l->state) {
        /* Telemetry is replaceable. Keep capacity for commands and storage replies. */
        Output *out=Q_NEW_X(Output,2,REPORT);
        if (out) {
            out->serial=0; out->stamp=0; out->acted=now*1000U;
            status(me,out,now);
            output_send(out); ++me->timing[4].count;
        } else ++me->telemetry_dropped;
        me->last_log=now;
        me->reported=l->state;
    }
    ++me->timing[5].count; ++me->timing[6].count;
    board_measure(false);
}
static void acknowledge(Output *out,unsigned command,bool ok)
{
    bench_format(out->text,sizeof(out->text),"ACK n=%lu cmd=%u ok=%u t_us=%lu\r\n",
        (unsigned long)out->serial,command,(unsigned)ok,(unsigned long)out->acted);
}
static void stats(Plane *me,Output *out,unsigned row)
{
    static char const *const names[]={"control","adc","command","flash","telemetry","loop_body","loop_period","command_latency"};
    if (row<8) {
        bench_format(out->text,sizeof(out->text),"STAT name=%s n=%lu timing=unavailable resolution_us=1000\r\n",
            names[row],(unsigned long)me->timing[row].count);
    } else if (row==8) {
        BenchTiming const *t=&me->intervals;
        bench_format(out->text,sizeof(out->text),"SAMPLE n=%lu min_us=%lu avg_us=%lu max_us=%lu jitter_min=%ld jitter_max=%ld skipped=%lu late_ms=%lu resolution_us=1000\r\n",
            (unsigned long)t->count,(unsigned long)t->minimum,(unsigned long)(t->count?t->total/t->count:0),
            (unsigned long)t->maximum,(long)me->jitter_min,(long)me->jitter_max,(unsigned long)me->control.skipped,(unsigned long)me->control.request_late_max);
    } else if (row==17) {
        bench_format(out->text,sizeof(out->text),"OWNER resource=flash requests=%lu max_ms=%lu resolution_ms=1\r\n",(unsigned long)me->owner_requests,(unsigned long)me->owner_wait_max);
    } else if (row==11) {
        extern uint32_t adc_timeouts,adc_service_max;
        bench_format(out->text,sizeof(out->text),"COUNTERS loop_skip=%lu command_late=%lu adc_timeouts=%lu adc_service_max_ms=%lu command_resolution_us=1000 telemetry_drop=%lu\r\n",
            (unsigned long)me->missed,(unsigned long)me->late,(unsigned long)adc_timeouts,(unsigned long)adc_service_max,(unsigned long)me->telemetry_dropped);
    }
}
static void command(Plane *me,Input const *in)
{
    uint32_t now=board_ms();
    Level *l=&me->control.level;
    bool ok=true;
    if (in->super.sig==STATS_ROW) {
        Output *out=reply(in->serial,in->stamp);
        stats(me,out,in->x);
        output_send(out);
        return;
    }
    ++me->commands;
    ++me->timing[2].count;
    if (in->command==CMD_LOAD || in->command==CMD_EXPORT ||
        (in->command==CMD_SAVE && me->tracking && now-me->stable_since>=300U && l->state==LEVEL_OK && !l->candidate_set)) {
        MediaEvent *request=Q_NEW(MediaEvent,MEDIA_REQ);
        request->serial=in->serial;
        request->stamp=in->stamp;
        request->command=in->command;
        request->requested_at=now;
        if (in->command==CMD_SAVE) {
            CalibrationResult *r=&request->record;
            memcpy(r->gravity,l->reference,sizeof(r->gravity));
            r->samples=l->samples; r->stable_ms=now-me->stable_since;
            r->limit_x=l->axis_limit[0]; r->limit_y=l->axis_limit[1];
            r->x_mdeg=l->axis_mdeg[0]; r->y_mdeg=l->axis_mdeg[1]; r->fixed_limits=l->fixed_limits;
        }
        QACTIVE_POST(AO_Storage,&request->super,0);
        return;
    }
    Output *out=reply(in->serial,in->stamp);
    switch (in->command) {
    case CMD_CAL: level_calibrate(l); ok=l->calibrating; break;
    case CMD_STATUS: status(me,out,now); break;
    case CMD_SAVE: ok=false; break;
    case CMD_LIMIT: ok=level_limits(l,in->x,in->y); break;
    case CMD_POT: l->fixed_limits=false; l->candidate_set=false; break;
    case CMD_PERIOD: me->control.sample_period=in->x; me->control.last_request=now; break;
    case CMD_PROBE: me->control.pending_command='n'; break;
    case CMD_RESET:
        me->owner_requests=me->owner_wait_max=0;
        memset(&me->intervals,0,sizeof(me->intervals)); memset(me->timing,0,sizeof(me->timing));
        me->previous_sample=me->jitter_min=me->jitter_max=me->missed=me->late=0;
        me->control.skipped=me->control.request_late_max=0;
        break;
    case CMD_STATS: break;
    default: ok=false; break;
    }
    if (!out->text[0]) acknowledge(out,in->command,ok);
    uint32_t latency=out->acted-in->stamp;
    bench_timing_add(&me->timing[7],latency);
    if (latency>20000U) ++me->late;
    board_command_marker();
    output_send(out);
}
static void media_reply(Plane *me,MediaEvent const *m)
{
    me->media_seq=m->sequence; me->media_phase=m->phase;
    if (!m->command) {
        if (!me->boot_reported) {
            Output *out=reply(0,0);
            bench_format(out->text,sizeof(out->text),"BOOT BenchLevel git=" BENCH_HEAD " source=" BENCH_SOURCE " clock=HAL_TICK_1ms HCLK=48000000 nv=%u\r\n",(unsigned)m->available);
            output_send(out);
            me->boot_reported=true;
        }
        return;
    }
    uint32_t wait=board_ms()-m->requested_at;
    ++me->owner_requests;
    if (wait>me->owner_wait_max) me->owner_wait_max=wait;
    ++me->timing[3].count;
    Level *l=&me->control.level;
    bool ok=m->ok;
    Output *out=reply(m->serial,m->stamp);
    if (m->command==CMD_LOAD && ok) {
        ok=l->state!=LEVEL_ERROR;
        if (ok) {
            memcpy(l->reference,m->record.gravity,sizeof(l->reference));
            l->fixed_limits=m->record.fixed_limits;
            l->axis_limit[0]=m->record.limit_x; l->axis_limit[1]=m->record.limit_y;
            l->calibrated=true; l->calibrating=l->filter_set=l->candidate_set=false;
            l->state=LEVEL_UNCAL; me->tracking=false;
        }
    }
    if (m->command==CMD_EXPORT) {
        extern uint32_t erase_attempts,erase_checked,erase_bad;
        bench_format(out->text,sizeof(out->text),"NV available=%u seq=%lu valid=%lu rejected=%lu failures=%lu done=%lu stable_ms=%lu samples=%lu x=%ld y=%ld erase=%lu checked=%lu bad=%lu\r\n",
            (unsigned)m->available,(unsigned long)m->sequence,(unsigned long)m->valid,(unsigned long)m->rejected,(unsigned long)m->failures,
            (unsigned long)m->done,(unsigned long)m->record.stable_ms,(unsigned long)m->record.samples,(long)m->record.x_mdeg,(long)m->record.y_mdeg,
            (unsigned long)erase_attempts,(unsigned long)erase_checked,(unsigned long)erase_bad);
    } else acknowledge(out,m->command,ok);
    board_command_marker();
    output_send(out);
}
static QState initial(Plane *me,QEvt const *e)
{
    (void)e;
    controller_init(&me->control,board_bus(),board_ms());
    QTimeEvt_armX(&me->tick,1,1);
    return Q_TRAN(&measuring);
}
static QState operating(Plane *me,QEvt const *e)
{
    switch (e->sig) {
    case BUS_IRQ: board_bus_service(); return Q_HANDLED();
    case STATS_ROW:
    case COMMAND: command(me,(Input const *)e); return Q_HANDLED();
    case MEDIA_REPLY: media_reply(me,(MediaEvent const *)e); return Q_HANDLED();
    default: return Q_SUPER(&QHsm_top);
    }
}
static QState measuring(Plane *me,QEvt const *e)
{
    if (e->sig==SERVICE) {
        service(me);
        if (me->control.level.state==LEVEL_ERROR) return Q_TRAN(&degraded);
        return Q_HANDLED();
    }
    return Q_SUPER(&operating);
}
static QState degraded(Plane *me,QEvt const *e)
{
    if (e->sig==SERVICE) {
        service(me);
        if (me->control.level.state!=LEVEL_ERROR) return Q_TRAN(&measuring);
        return Q_HANDLED();
    }
    return Q_SUPER(&operating);
}
void plane_start(void)
{
    static QEvtPtr queue[12];
    BENCH_STACK(stack,288);
    QActive_ctor(AO_Plane,Q_STATE_CAST(&initial));
    QTimeEvt_ctorX(&plane.tick,AO_Plane,SERVICE,0);
    BENCH_NAME(AO_Plane,"Plane");
    QActive_start(AO_Plane,QF_prioSpec(3,3),queue,Q_DIM(queue),BENCH_STACK_ARGS(stack),0);
}

#include "product.h"

typedef struct {
    QActive super;
    QTimeEvt step;
    CalibrationStore journal;
} Storage;
static Storage storage;
QActive *const AO_Storage=&storage.super;
static QState idle(Storage *me,QEvt const *e);
static QState writing(Storage *me,QEvt const *e);

static void notify(Storage *me,MediaEvent const *in,bool ok)
{
    CalibrationStore const *s=&me->journal;
    MediaEvent *r=Q_NEW(MediaEvent,MEDIA_REPLY);
    r->serial=in?in->serial:0;
    r->stamp=in?in->stamp:0;
    r->requested_at=in?in->requested_at:0;
    r->command=in?in->command:0;
    r->ok=ok; r->record=s->saved; r->sequence=s->sequence; r->phase=s->phase;
    r->available=s->available; r->valid=s->valid; r->rejected=s->rejected;
    r->failures=s->failures; r->done=s->completed;
    QACTIVE_POST(AO_Plane,&r->super,0);
}
static QState initial(Storage *me,QEvt const *e)
{
    (void)e;
    calibration_scan(&me->journal,board_media());
    return Q_TRAN(&idle);
}
static QState idle(Storage *me,QEvt const *e)
{
    if (e->sig==START_IO) { notify(me,0,true); return Q_HANDLED(); }
    if (e->sig==MEDIA_REQ) {
        MediaEvent const *r=(MediaEvent const *)e;
        if (r->command==CMD_SAVE && calibration_save(&me->journal,&r->record)) {
            notify(me,r,true);
            return Q_TRAN(&writing);
        }
        notify(me,r,r->command==CMD_EXPORT || (r->command==CMD_LOAD && me->journal.phase==CAL_IDLE && me->journal.available));
        return Q_HANDLED();
    }
    return Q_SUPER(&QHsm_top);
}
static QState writing(Storage *me,QEvt const *e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG: QTimeEvt_armX(&me->step,1,1); return Q_HANDLED();
    case Q_EXIT_SIG: (void)QTimeEvt_disarm(&me->step); return Q_HANDLED();
    case MEDIA_STEP:
        if (board_media_step(&me->journal)) { notify(me,0,true); return Q_TRAN(&idle); }
        return Q_HANDLED();
    case MEDIA_REQ: {
        MediaEvent const *r=(MediaEvent const *)e;
        notify(me,r,r->command==CMD_EXPORT);
        return Q_HANDLED();
    }
    default: return Q_SUPER(&QHsm_top);
    }
}
void storage_start(void)
{
    static QEvtPtr queue[8];
    BENCH_STACK(stack,192);
    QActive_ctor(AO_Storage,Q_STATE_CAST(&initial));
    QTimeEvt_ctorX(&storage.step,AO_Storage,MEDIA_STEP,0);
    BENCH_NAME(AO_Storage,"Storage");
    QActive_start(AO_Storage,QF_prioSpec(1,1),queue,Q_DIM(queue),BENCH_STACK_ARGS(stack),0);
}

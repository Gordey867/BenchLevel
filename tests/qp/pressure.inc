/* Host-only fault injections. Time advances explicitly in the test driver. */
static void pressure(void)
{
    QEvt const *held[52];
    unsigned n=0;
    for (;;) {
        Input *in;
        in=Q_NEW_X(Input,0,RX_CHAR);
        if (!in) break;
        assert(n<Q_DIM(held));
        held[n++]=&in->super;
    }
    assert(n==Q_DIM(held));
    while (n) QF_gc(held[--n]);
    puts("PASS bounded pool exhaustion: 52 held, next allocation rejected, 52 released");
    static const QEvt late=QEVT_INITIALIZER(MEDIA_STEP);
    QACTIVE_POST(AO_Storage,&late,0);
    drain();
    expect(issue("EXPORT"),"seq=1 valid=1");
    static const QEvt inert=QEVT_INITIALIZER(TX_END);
    unsigned accepted=0;
    while (QACTIVE_POST_X(AO_Storage,&inert,1,0)) ++accepted;
    /* Native QP queue has its own front slot in addition to the ring. */
    assert(accepted==8);
    drain();
    puts("PASS native host queue margin=1: 8 accepted, next rejected; stale step left journal at generation 1");
}

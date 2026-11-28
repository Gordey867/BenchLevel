#include "product.h"
#include "board.h"

static const QEvt interrupt=QEVT_INITIALIZER(BUS_IRQ);
/* Plane submits one transfer at a time. The IRQ moves bytes while active;
 * STOP/error hands the result back to Plane before the next bus phase. */
static struct {
    volatile BusResult result;
    uint8_t addr,tx[2],*rx;
    unsigned pos,ntx,nrx;
    bool receiving;
    volatile bool read_due;
} transfer;
#define BUS_IE (I2C_CR1_STOPIE|I2C_CR1_NACKIE|I2C_CR1_ERRIE|I2C_CR1_RXIE|I2C_CR1_TXIE)
static void phase(bool receive)
{
    transfer.receiving=receive; transfer.pos=0;
    unsigned count=receive?transfer.nrx:transfer.ntx;
    I2C1->ICR=I2C_ICR_STOPCF|I2C_ICR_NACKCF|I2C_ICR_BERRCF|I2C_ICR_ARLOCF|I2C_ICR_OVRCF;
    I2C1->CR1 &= ~BUS_IE;
    I2C1->CR2=((uint32_t)transfer.addr<<1)|(count<<I2C_CR2_NBYTES_Pos)|I2C_CR2_AUTOEND|I2C_CR2_START|(receive?I2C_CR2_RD_WRN:0);
    I2C1->CR1=(I2C1->CR1&~BUS_IE)|I2C_CR1_STOPIE|I2C_CR1_NACKIE|I2C_CR1_ERRIE|(receive?I2C_CR1_RXIE:I2C_CR1_TXIE);
}
static BusResult begin(uint8_t addr,uint8_t reg,uint8_t *rx,unsigned n,uint8_t value)
{
    if (transfer.result==BUS_PENDING || (I2C1->ISR&I2C_ISR_BUSY)) return BUS_BUSY;
    transfer.read_due=false; transfer.addr=addr; transfer.tx[0]=reg; transfer.tx[1]=value; transfer.ntx=rx?1:2;
    transfer.rx=rx; transfer.nrx=n; transfer.result=BUS_PENDING;
    phase(false);
    return BUS_PENDING;
}
static BusResult read_reg(void *ctx,uint8_t addr,uint8_t reg,uint8_t *out,size_t n)
{ (void)ctx; return begin(addr,reg,out,n,0); }
static BusResult write_reg(void *ctx,uint8_t addr,uint8_t reg,uint8_t value)
{ (void)ctx; return begin(addr,reg,0,0,value); }
static BusResult result(void *ctx)
{
    (void)ctx;
    if (transfer.read_due && !(I2C1->ISR&I2C_ISR_BUSY)) {
        transfer.read_due=false;
        phase(true);
    }
    return transfer.result;
}
static void cancel(void *ctx)
{
    (void)ctx;
    NVIC_DisableIRQ(I2C1_IRQn);
    I2C1->CR1 &= ~(BUS_IE|I2C_CR1_PE);
    transfer.read_due=false;
    transfer.result=BUS_TIMEOUT;
    I2C1->CR1 |= I2C_CR1_PE;
    NVIC_ClearPendingIRQ(I2C1_IRQn);
    NVIC_EnableIRQ(I2C1_IRQn);
}
Bus board_bus(void)
{
    transfer.result=BUS_OK;
    return (Bus){0,read_reg,write_reg,result,cancel};
}
void I2C1_IRQHandler(void)
{
    const uint32_t flags=I2C1->ISR;
    const uint32_t enabled=I2C1->CR1;
    bool failed=(flags&(I2C_ISR_NACKF|I2C_ISR_BERR|I2C_ISR_ARLO|I2C_ISR_OVR))!=0;
    if (!failed && (flags&I2C_ISR_RXNE) && (enabled&I2C_CR1_RXIE)) {
        transfer.rx[transfer.pos++]=(uint8_t)I2C1->RXDR;
        if (transfer.pos==transfer.nrx) I2C1->CR1 &= ~I2C_CR1_RXIE;
    } else if (!failed && (flags&I2C_ISR_TXIS) && (enabled&I2C_CR1_TXIE)) {
        I2C1->TXDR=transfer.tx[transfer.pos++];
        if (transfer.pos==transfer.ntx) I2C1->CR1 &= ~I2C_CR1_TXIE;
    }
    if (!(flags&I2C_ISR_STOPF) && !failed) return;

    I2C1->CR1 &= ~BUS_IE;
    I2C1->ICR=I2C_ICR_STOPCF|I2C_ICR_NACKCF|I2C_ICR_BERRCF|I2C_ICR_ARLOCF|I2C_ICR_OVRCF;
    if (failed) {
        if (!(I2C1->ISR&I2C_ISR_TXE)) I2C1->ISR=I2C_ISR_TXE;
        transfer.result=(flags&I2C_ISR_NACKF)?BUS_NACK:BUS_ERROR;
    } else if (transfer.pos!=(transfer.receiving?transfer.nrx:transfer.ntx)) {
        transfer.result=BUS_ERROR;
    } else if (!transfer.receiving && transfer.nrx) {
        transfer.read_due=true;
    } else {
        transfer.result=BUS_OK;
    }
    BaseType_t woken=pdFALSE;
    QACTIVE_POST_FROM_ISR(AO_Plane,&interrupt,&woken,0);
    portYIELD_FROM_ISR(woken);
}
void board_bus_service(void) { (void)result(0); }

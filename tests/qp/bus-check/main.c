/* Exercise the linked bus callbacks against the C031 register protocol.
 * The register mock advances explicitly, so this test makes no timing claim. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "bus.h"
typedef struct { uint32_t ISR, ICR, CR1, CR2, RXDR, TXDR; } Registers;
static Registers regs;
#define I2C1 (&regs)
#define I2C_CR1_PE 1u
#define I2C_CR1_TXIE 2u
#define I2C_CR1_RXIE 4u
#define I2C_CR1_NACKIE 16u
#define I2C_CR1_STOPIE 32u
#define I2C_CR1_ERRIE 128u
#define I2C_CR2_RD_WRN (1u<<10)
#define I2C_CR2_START (1u<<13)
#define I2C_CR2_AUTOEND (1u<<25)
#define I2C_CR2_NBYTES_Pos 16u
#define I2C_ISR_TXE 1u
#define I2C_ISR_TXIS 2u
#define I2C_ISR_RXNE 4u
#define I2C_ISR_NACKF 16u
#define I2C_ISR_STOPF 32u
#define I2C_ISR_BERR 256u
#define I2C_ISR_ARLO 512u
#define I2C_ISR_OVR 1024u
#define I2C_ISR_BUSY (1u<<15)
#define I2C_ICR_STOPCF I2C_ISR_STOPF
#define I2C_ICR_NACKCF I2C_ISR_NACKF
#define I2C_ICR_BERRCF I2C_ISR_BERR
#define I2C_ICR_ARLOCF I2C_ISR_ARLO
#define I2C_ICR_OVRCF I2C_ISR_OVR
typedef int QEvt;
#define QEVT_INITIALIZER(x) (x)
enum { BUS_IRQ=1 };
typedef int BaseType_t;
#define pdFALSE 0
#define QACTIVE_POST_FROM_ISR(a,b,c,d) notify(b)
#define portYIELD_FROM_ISR(v) (void)(v)
#define NVIC_DisableIRQ(v) ((void)0)
#define NVIC_ClearPendingIRQ(v) ((void)0)
#define NVIC_EnableIRQ(v) ((void)0)
static unsigned completed;
static void notify(const QEvt *event) { assert(*event==BUS_IRQ); ++completed; }
#include "bus-under-test.inc"
static void raise_irq(uint32_t flags,uint8_t data)
{
    regs.ISR=flags; regs.RXDR=data; I2C1_IRQHandler(); regs.ISR=0;
}
int main(void)
{
    Bus driver=board_bus();
    uint8_t data[14]={0};
    assert(driver.read(NULL,0x68,0x3b,data,sizeof data)==BUS_PENDING);
    assert(driver.read(NULL,0x68,0x75,data,1)==BUS_BUSY);
    raise_irq(I2C_ISR_TXIS,0); assert(regs.TXDR==0x3b);
    raise_irq(I2C_ISR_STOPF,0); assert(completed==1);
    board_bus_service(); assert(regs.CR2&I2C_CR2_RD_WRN);
    assert((regs.CR2>>16&255u)==14);
    for (unsigned i=0;i<14;i++) {
        raise_irq(I2C_ISR_RXNE|(i==13?I2C_ISR_STOPF:0),i+1);
        assert(data[i]==i+1);
    }
    assert(driver.poll(NULL)==BUS_OK && completed==2);
    assert(driver.write(NULL,0x68,0x6b,1)==BUS_PENDING);
    raise_irq(I2C_ISR_TXIS,0); assert(regs.TXDR==0x6b);
    raise_irq(I2C_ISR_TXIS,0); assert(regs.TXDR==1);
    raise_irq(I2C_ISR_STOPF,0); assert(driver.poll(NULL)==BUS_OK);
    assert(driver.read(NULL,0x69,0x75,data,1)==BUS_PENDING);
    raise_irq(I2C_ISR_NACKF|I2C_ISR_STOPF,0); assert(driver.poll(NULL)==BUS_NACK);
    assert(driver.read(NULL,0x68,0x75,data,1)==BUS_PENDING);
    driver.cancel(NULL); assert(driver.poll(NULL)==BUS_TIMEOUT);
    assert(driver.read(NULL,0x68,0x75,data,1)==BUS_PENDING);
    raise_irq(I2C_ISR_TXIS,0); raise_irq(I2C_ISR_STOPF,0); board_bus_service();
    raise_irq(I2C_ISR_RXNE|I2C_ISR_STOPF,0x68); assert(data[0]==0x68 && driver.poll(NULL)==BUS_OK);
    puts("PASS register model: 14-byte read, concurrent busy, two-byte write, NACK, timeout and WHO_AM_I recovery");
}

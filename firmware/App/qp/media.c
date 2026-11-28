#include "product.h"
#include "board.h"
#include <string.h>

#define MEDIA_BASE 0x08007000UL
#define MEDIA_END (2U*CAL_PAGE_BYTES)
static bool hw_active,completed_ok;
static uint32_t started;
uint32_t erase_attempts,erase_checked,erase_bad=UINT32_MAX;
static void read_media(void *ctx,uint32_t offset,void *out,uint32_t length)
{
    (void)ctx;
    if (offset<=MEDIA_END && length<=MEDIA_END-offset) memcpy(out,(void const *)(MEDIA_BASE+offset),length);
}
static bool erase_result(void *ctx,unsigned page) { (void)ctx; return page<2 && completed_ok; }
static bool program_result(void *ctx,uint32_t off,const uint8_t bytes[8])
{ (void)ctx; (void)bytes; return off<=MEDIA_END-8 && completed_ok; }
CalibrationMedia board_media(void) { return (CalibrationMedia){0,read_media,erase_result,program_result}; }
static bool launch(CalibrationStore const *s)
{
    if (FLASH->SR&(FLASH_SR_BSY1|FLASH_SR_CFGBSY)) return false;
    if (s->destination>MEDIA_END-CAL_RECORD_BYTES || s->destination%CAL_RECORD_BYTES) return false;
    if (HAL_FLASH_Unlock()!=HAL_OK) return false;
    FLASH->SR=FLASH_FLAG_ALL_ERRORS|FLASH_SR_EOP;
    uint32_t off=s->destination;
    if (s->phase==CAL_ERASE) {
        ++erase_attempts; erase_checked=0; erase_bad=UINT32_MAX;
        FLASH->CR=(FLASH->CR&~FLASH_CR_PNB)|FLASH_CR_PER|((14U+off/CAL_PAGE_BYTES)<<FLASH_CR_PNB_Pos);
        FLASH->CR |= FLASH_CR_STRT;
    } else {
        uint32_t words[2];
        if (s->unit>=8U) { HAL_FLASH_Lock(); return false; }
        memcpy(words,s->bytes+s->unit*8U,8);
        volatile uint32_t *dst=(volatile uint32_t *)(MEDIA_BASE+off+s->unit*8U);
        FLASH->CR |= FLASH_CR_PG;
        uint32_t mask=__get_PRIMASK(); __disable_irq();
        dst[0]=words[0]; __ISB(); dst[1]=words[1];
        __set_PRIMASK(mask);
    }
    return true;
}
bool board_media_step(CalibrationStore *s)
{
    if (s->phase==CAL_VERIFY) calibration_write_step(s);
    else if (!hw_active) {
        GPIOA->BSRR=GPIO_PIN_6;
        started=board_ms();
        hw_active=launch(s);
        if (hw_active) return false;
        completed_ok=false;
        calibration_write_step(s);
    } else {
        uint32_t sr=FLASH->SR;
        bool busy=(sr&(FLASH_SR_BSY1|FLASH_SR_CFGBSY))!=0;
        if (busy && board_ms()-started<100U) return false;
        completed_ok=!busy && !(sr&FLASH_FLAG_ALL_ERRORS);
        if (!busy) {
            FLASH->CR &= ~(FLASH_CR_PER|FLASH_CR_PG|FLASH_CR_PNB);
            HAL_FLASH_Lock();
        }
        if (completed_ok && s->phase==CAL_ERASE) {
            uint32_t off=(s->destination/CAL_PAGE_BYTES)*CAL_PAGE_BYTES;
            for (unsigned i=0;i<CAL_PAGE_BYTES;i+=4) {
                ++erase_checked;
                if (*(volatile uint32_t *)(MEDIA_BASE+off+i)!=UINT32_MAX) {
                    erase_bad=off+i; completed_ok=false; break;
                }
            }
        }
        hw_active=false;
        calibration_write_step(s);
    }
    GPIOA->BSRR=(uint32_t)GPIO_PIN_6<<16;
    return s->phase==CAL_IDLE || s->phase==CAL_FAILED;
}

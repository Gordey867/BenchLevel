#include "board.h"
#include "perf.h"
#include "product.h"

static void pin(GPIO_TypeDef *port,uint16_t pins,uint32_t mode,uint32_t pull,uint32_t af)
{
    GPIO_InitTypeDef config={0};
    config.Pin=pins; config.Mode=mode; config.Pull=pull; config.Alternate=af;
    HAL_GPIO_Init(port,&config);
}
int main(void)
{
    bench_stack_paint();
    if (HAL_Init()!=HAL_OK) Q_onError("hal",1);
    __HAL_RCC_SYSCFG_CLK_ENABLE(); __HAL_RCC_PWR_CLK_ENABLE();
    /* C031 reset selects HSI. Set the latency before removing its divider. */
    MODIFY_REG(FLASH->ACR,FLASH_ACR_LATENCY,FLASH_LATENCY_1);
    if ((FLASH->ACR&FLASH_ACR_LATENCY)!=FLASH_LATENCY_1) Q_onError("latency",1);
    MODIFY_REG(RCC->CR,RCC_CR_HSIDIV|RCC_CR_SYSDIV,RCC_HSI_DIV1|RCC_SYSCLK_DIV1);
    SystemCoreClockUpdate();
    if (SystemCoreClock!=48000000U || HAL_InitTick(TICK_INT_PRIORITY)!=HAL_OK) Q_onError("clock",1);
    __HAL_RCC_GPIOA_CLK_ENABLE(); __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_USART2_CLK_ENABLE(); __HAL_RCC_I2C1_CLK_ENABLE(); __HAL_RCC_ADC_CLK_ENABLE();
    pin(GPIOB,CAL_PIN,GPIO_MODE_INPUT,GPIO_PULLUP,0);
    pin(GPIOA,GPIO_PIN_0,GPIO_MODE_ANALOG,GPIO_NOPULL,0);
    pin(GPIOA,Led_Pin|ADC_MARK_PIN|BUS_MARK_PIN,GPIO_MODE_OUTPUT_PP,GPIO_NOPULL,0);
    pin(GPIOA,GPIO_PIN_2,GPIO_MODE_AF_PP,GPIO_NOPULL,GPIO_AF1_USART2);
    pin(GPIOA,GPIO_PIN_3,GPIO_MODE_AF_PP,GPIO_PULLUP,GPIO_AF1_USART2);
    pin(GPIOB,GPIO_PIN_8|GPIO_PIN_9,GPIO_MODE_AF_OD,GPIO_NOPULL,GPIO_AF6_I2C1);
    I2C1->TIMINGR=0x20303E5D;
    I2C1->CR1=I2C_CR1_PE;
    USART2->BRR=(48000000U+57600U)/115200U;
    USART2->CR1=USART_CR1_RE|USART_CR1_TE|USART_CR1_UE;

    ADC_HandleTypeDef adc={0};
    adc.Instance=ADC1;
    adc.Init.ClockPrescaler=ADC_CLOCK_SYNC_PCLK_DIV4;
    adc.Init.Resolution=ADC_RESOLUTION_12B;
    adc.Init.ScanConvMode=ADC_SCAN_SEQ_FIXED;
    adc.Init.EOCSelection=ADC_EOC_SINGLE_CONV;
    adc.Init.NbrOfConversion=1;
    adc.Init.ExternalTrigConv=ADC_SOFTWARE_START;
    adc.Init.Overrun=ADC_OVR_DATA_OVERWRITTEN;
    adc.Init.SamplingTimeCommon1=ADC_SAMPLETIME_79CYCLES_5;
    adc.Init.SamplingTimeCommon2=ADC_SAMPLETIME_79CYCLES_5;
    adc.Init.TriggerFrequencyMode=ADC_TRIGGER_FREQ_HIGH;
    ADC_ChannelConfTypeDef channel={0};
    channel.Channel=ADC_CHANNEL_0; channel.Rank=ADC_RANK_CHANNEL_NUMBER;
    channel.SamplingTime=ADC_SAMPLINGTIME_COMMON_1;
    if (HAL_ADC_Init(&adc)!=HAL_OK || HAL_ADC_ConfigChannel(&adc,&channel)!=HAL_OK) Q_onError("adc",1);
    bench_init();
    extern void bench_rtos_start(void);
    bench_rtos_start();
    return 0;
}

#include "chip.h"
#include "hal.h"

volatile uint32_t hal_ms;
volatile uint32_t hal_slots;

static volatile uint16_t mic_buf[2 * SLOT_RAW], pwm_buf[2 * SLOT_RAW];
static volatile uint8_t free_half;
static bool fast_clock, crystal;
uint32_t hal_pwm_top = 1124;            /* 72 MHz / 1125 = 64 kHz */

/* ---- what differs between the two chips ---- */

#ifdef CHIP_STM32F103

#define SYST_CSR (*(reg32 *)0xE000E010u)
#define SYST_RVR (*(reg32 *)0xE000E014u)
#define SYST_CVR (*(reg32 *)0xE000E018u)
#define IRQ_HANDLER

static void tick_setup(uint32_t hz)
{
    SYST_RVR = hz / 1000 - 1;
    SYST_CVR = 0;
    SYST_CSR = 7;                      /* core clock, interrupt, on */
}
static void tick_ack(void) {}
static void irq_setup(void) { IRQ_ENABLE_REG[0] = 1u << IRQ_DMA1_CH1_ST; }
static void flash_speed(void) { FLASHR->ACR = 0x12; }      /* 2 wait states, prefetch */

__attribute__((noinline)) void hal_sleep(void) { __asm volatile("dsb\n wfi"); }

#else /* CHIP_CH32V203 */

#define STK_CTLR (*(reg32 *)0xE000F000u)
#define STK_SR   (*(reg32 *)0xE000F004u)
#define STK_CNTL (*(reg32 *)0xE000F008u)
#define STK_CNTH (*(reg32 *)0xE000F00Cu)
#define STK_CMPL (*(reg32 *)0xE000F010u)
#define STK_CMPH (*(reg32 *)0xE000F014u)
#define PFIC_SCTLR (*(reg32 *)0xE000ED10u)
#define IRQ_HANDLER __attribute__((interrupt("machine")))
#define IRQ_SYSTICK_WCH 12u

static void tick_setup(uint32_t hz)
{
    STK_CTLR = 0;
    STK_SR = 0;
    STK_CMPL = hz / 1000 - 1;
    STK_CMPH = 0;
    STK_CNTL = 0;
    STK_CNTH = 0;
    STK_CTLR = 0xF;                    /* on, interrupt, core clock, restart at compare value */
}
static void tick_ack(void) { STK_SR = 0; }
static void irq_setup(void)
{
    uint32_t n = IRQ_DMA1_CH1_ST + 16;
    IRQ_ENABLE_REG[0] = 1u << IRQ_SYSTICK_WCH | 1u << n;
}
static void flash_speed(void) {}       /* the CH32V203 sets its flash timing by itself */

__attribute__((noinline)) void hal_sleep(void)
{
    PFIC_SCTLR &= ~(1u << 3);          /* plain wait for interrupt */
    __asm volatile("wfi");
}

#endif

IRQ_HANDLER void SysTick_Handler(void) { tick_ack(); hal_ms++; }

IRQ_HANDLER void DMA1_Channel1_IRQHandler(void)
{
    uint32_t f = DMA1->ISR;
    DMA1->IFCR = 0xF;
    free_half = (f & 2) ? 1 : 0;       /* transfer complete: second half was just filled */
    hal_slots++;
}

/* ---- pins ---- */

enum { IN_ANALOG = 0x0, IN_FLOAT = 0x4, IN_PULL = 0x8, OUT_2MHZ = 0x2, OUT_50MHZ = 0x3,
       AF_2MHZ = 0xA, AF_50MHZ = 0xB };

static void pin_mode(uint8_t pin, uint32_t mode)
{
    gpio_t *g = GPIO(pin >> 4);
    reg32 *cr = (pin & 8) ? &g->CRH : &g->CRL;
    uint32_t sh = (pin & 7u) * 4;
    *cr = (*cr & ~(0xFu << sh)) | mode << sh;
}

void pin_write(uint8_t pin, bool level)
{
    GPIO(pin >> 4)->BSRR = 1u << ((pin & 15) + (level ? 0 : 16));
}

bool pin_read(uint8_t pin) { return GPIO(pin >> 4)->IDR >> (pin & 15) & 1; }

static void output(uint8_t pin, bool level) { pin_write(pin, level); pin_mode(pin, OUT_2MHZ); }
static void input_pull(uint8_t pin, bool up) { pin_mode(pin, IN_PULL); pin_write(pin, up); }

/* ---- clocks and time ---- */

void hal_delay_us(uint32_t us)
{
    /* Each round takes at least 3 clock cycles, so this never comes out short. */
    for (volatile uint32_t n = us * (fast_clock ? 24 : 3); n; n--) {}
}

static bool wait_for(reg32 *r, uint32_t mask, uint32_t want)
{
    for (uint32_t n = 0; n < 20000; n++)
        if ((*r & mask) == want) return true;
    return false;
}

#define CFGR_BUSES (1u << 15 | 4u << 8)    /* ADC clock /6, slow bus /2 */

void hal_clock(bool fast)
{
    if (fast == fast_clock) return;
    if (fast) {
        /* Crystal: 8 MHz * 9 = 72 MHz. Without one: internal 8 MHz / 2 * 16 = 64 MHz.
         * Both divide down to exactly 64 kHz. */
        uint32_t cfgr = CFGR_BUSES | (crystal ? 7u << 18 | 1u << 16 : 14u << 18);
        RCC->CFGR = cfgr | (crystal ? 1 : 0);
        RCC->CR |= 1u << 24;
        if (wait_for(&RCC->CR, 1u << 25, 1u << 25)) {
            RCC->CFGR = cfgr | 2;
            wait_for(&RCC->CFGR, 0xC, 0x8);
        } else {
            fast = false;                                   /* stay slow, but keep time */
        }
    } else {
        RCC->CFGR = (RCC->CFGR & ~3u) | (crystal ? 1 : 0);
        wait_for(&RCC->CFGR, 0xC, crystal ? 0x4 : 0);
        RCC->CR &= ~(1u << 24);
        wait_for(&RCC->CR, 1u << 25, 0);
    }
    fast_clock = fast;
    uint32_t hz = !fast ? 8000000 : crystal ? 72000000 : 64000000;
    tick_setup(hz);
    USART1->BRR = (hz + 57600) / 115200;
}

bool hal_crystal_ok(void) { return crystal; }

void hal_watchdog(void) { IWDG->KR = 0xAAAA; }

/* ---- radio bus ---- */

uint8_t hal_spi(uint8_t out)
{
    SPI1->DR = out;
    while (!(SPI1->SR & 1)) {}
    return (uint8_t)SPI1->DR;
}

/* ---- audio ---- */

#define PWM_CCR (&TIM1->CCR1)[PWM_CHANNEL - 1]

static void audio_setup(void)
{
    TIM1->PSC = 0;
    TIM1->ARR = hal_pwm_top;
#if PWM_CHANNEL <= 2
    TIM1->CCMR1 = 0x68u << (8 * (PWM_CHANNEL - 1));        /* PWM mode 1, buffered */
#else
    TIM1->CCMR2 = 0x68u << (8 * (PWM_CHANNEL - 3));
#endif
    TIM1->DIER = 1u << 8;                                   /* DMA request at every period */

    TIM3->PSC = 0;
    TIM3->ARR = hal_pwm_top;                                    /* same period as the PWM */
    TIM3->CR2 = 2u << 4;                                    /* trigger the converter at every period */

    ADC1->SMPR2 = ADC_CH_MIC < 10 ? 3u << (3 * ADC_CH_MIC) : 0;    /* 28.5 cycles */
    ADC1->CR2 = 1;
    hal_delay_us(10);
    ADC1->CR2 |= 1u << 3;
    wait_for(&ADC1->CR2, 1u << 3, 0);
    ADC1->CR2 |= 1u << 2;                                   /* self calibration */
    wait_for(&ADC1->CR2, 1u << 2, 0);
    ADC1->CR2 = 0;
}

void hal_audio_start(void)
{
    for (int i = 0; i < 2 * SLOT_RAW; i++) { mic_buf[i] = 2048; pwm_buf[i] = (uint16_t)(hal_pwm_top / 2); }

    /* Channel 5: memory to PWM, 16 bit, circular. */
    DMA1->CH[4].CPAR = (uint32_t)(uintptr_t)&PWM_CCR;
    DMA1->CH[4].CMAR = (uint32_t)(uintptr_t)pwm_buf;
    DMA1->CH[4].CNDTR = 2 * SLOT_RAW;
    DMA1->CH[4].CCR = 1u << 10 | 1u << 8 | 1u << 7 | 1u << 5 | 1u << 4 | 1;
    /* Channel 1: converter to memory, high priority, interrupts at half and full. */
    DMA1->IFCR = 0xF;
    DMA1->CH[0].CPAR = (uint32_t)(uintptr_t)&ADC1->DR;
    DMA1->CH[0].CMAR = (uint32_t)(uintptr_t)mic_buf;
    DMA1->CH[0].CNDTR = 2 * SLOT_RAW;
    DMA1->CH[0].CCR = 2u << 12 | 1u << 10 | 1u << 8 | 1u << 7 | 1u << 5 | 1u << 2 | 1u << 1 | 1;

    ADC1->SQR3 = ADC_CH_MIC;
    ADC1->CR2 = 1u << 20 | 4u << 17 | 1u << 8 | 1;          /* started by TIM3, results by DMA */

    PWM_CCR = hal_pwm_top / 2;
    TIM1->CNT = 0;
    TIM3->CNT = hal_pwm_top * 3 / 4;       /* sample in the quiet part, away from the PWM edges */
    TIM1->SR = 0;
    TIM1->CCER = 1u << (4 * (PWM_CHANNEL - 1));
    TIM1->BDTR = 1u << 15;                                  /* output on */
    TIM1->CR1 = 0x81;
    TIM3->CR1 = 1;
}

void hal_audio_stop(void)
{
    TIM3->CR1 = 0;
    TIM1->CR1 = 0;
    TIM1->BDTR = 0;                    /* output off: the pin floats, the filter holds its level */
    TIM1->CCER = 0;
    ADC1->CR2 = 0;
    DMA1->CH[0].CCR = 0;
    DMA1->CH[4].CCR = 0;
    DMA1->IFCR = 0xF;
}

const volatile uint16_t *hal_mic_half(void) { return &mic_buf[free_half ? SLOT_RAW : 0]; }
volatile uint16_t *hal_pwm_half(void) { return &pwm_buf[free_half ? SLOT_RAW : 0]; }

/* ---- battery ---- */

static uint32_t adc_once(uint32_t channel)
{
    ADC1->SQR3 = channel;
    ADC1->SR = 0;
    ADC1->CR2 |= 1u << 22;
    return wait_for(&ADC1->SR, 2, 2) ? ADC1->DR & 0xFFF : 0;
}

uint32_t hal_battery_mv(void)
{
    /* Compare with the chip's own 1.2 V reference, so the answer stays right when the battery is so
     * low that the 3.3 V supply sags with it. */
    uint32_t smp2 = ADC1->SMPR2;
    ADC1->SMPR2 = smp2 | 7u << (3 * ADC_CH_BAT);
    ADC1->SMPR1 = 7u << 21;            /* channel 17 */
    ADC1->CR2 = 1u << 23 | 1u << 20 | 7u << 17 | 1;         /* reference on, started by software */
    hal_delay_us(20);
    uint32_t ref = 0, bat = 0;
    for (int i = 0; i < 8; i++) { ref += adc_once(17); bat += adc_once(ADC_CH_BAT); }
    ADC1->CR2 = 0;
    ADC1->SMPR2 = smp2;
    if (ref == 0) return 0;
    return bat * 1200 / ref * BAT_DIV_NUM / BAT_DIV_DEN;
}

uint32_t hal_unique(void)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < 3; i++)
        for (int b = 0; b < 32; b += 8) h = (h ^ (CHIP_UID[i] >> b & 0xFF)) * 16777619u;
    return h ^ h >> 16;
}

/* ---- settings memory ---- */

#define NV_BASE 0x0800F000u

const volatile uint16_t *hal_nv(void) { return (const volatile uint16_t *)NV_BASE; }

static void flash_open(void)
{
    FLASHR->KEYR = 0x45670123;
    FLASHR->KEYR = 0xCDEF89AB;
    FLASHR->SR = 0x34;
}
static void flash_wait(void) { while (FLASHR->SR & 1) {} }

void hal_nv_erase(void)
{
    flash_open();
#ifdef CHIP_STM32F103
    const uint32_t page = 1024;
#else
    const uint32_t page = 4096;
#endif
    for (uint32_t a = NV_BASE; a < NV_BASE + 4096; a += page) {
        flash_wait();
        FLASHR->CR |= 2;
        FLASHR->AR = a;
        FLASHR->CR |= 0x40;
        flash_wait();
        FLASHR->CR &= ~2u;
        hal_watchdog();
    }
    FLASHR->CR |= 0x80;
}

void hal_nv_write(uint32_t index, uint16_t value)
{
    flash_open();
    flash_wait();
    FLASHR->CR |= 1;
    ((volatile uint16_t *)NV_BASE)[index] = value;
    flash_wait();
    FLASHR->CR &= ~1u;
    FLASHR->CR |= 0x80;
}

/* ---- debug port: never waits, drops text when the buffer is full ---- */

static char log_buf[256];
static uint8_t log_in, log_out;

void log_str(const char *s)
{
    while (*s && (uint8_t)(log_in + 1) != log_out) log_buf[log_in++] = *s++;
}

void log_num(int32_t v)
{
    char t[12];
    int i = 11;
    uint32_t u = v < 0 ? 0u - (uint32_t)v : (uint32_t)v;
    t[i] = 0;
    do { t[--i] = (char)('0' + u % 10); u /= 10; } while (u);
    if (v < 0) t[--i] = '-';
    log_str(&t[i]);
}

void hal_log_poll(void)
{
    while (log_out != log_in && USART1->SR & 0x80) USART1->DR = (uint8_t)log_buf[log_out++];
}

/* ---- start ---- */

void hal_init(void)
{
    /* The code before main leaves the chip on its internal 8 MHz clock. */
    RCC->AHBENR |= 1;                                       /* DMA1 */
    RCC->APB1ENR |= 1u << 1;                                /* TIM3 */
    /* USART1, SPI1, TIM1, ADC1, ports A and B */
    RCC->APB2ENR |= 1u << 14 | 1u << 12 | 1u << 11 | 1u << 9 | 3u << 2;

    output(PIN_AMP_EN, !AMP_EN_ON);                         /* first: some amplifier modules start up on */
    output(PIN_MIC_EN, !MIC_EN_ON);
    output(PIN_NRF_CE, 0);
    output(PIN_NRF_CSN, 1);
    output(PIN_LED_TX, !LED_ON);
    output(PIN_LED_RX, !LED_ON);
    pin_mode(PIN_NRF_SCK, AF_50MHZ);
    pin_mode(PIN_NRF_MOSI, AF_50MHZ);
    pin_mode(PIN_NRF_MISO, IN_FLOAT);
    input_pull(PIN_NRF_IRQ, 1);
    input_pull(PIN_PTT, 1);
    input_pull(PIN_UP, 1);
    input_pull(PIN_DOWN, 1);
    input_pull(PIN_CH, 1);
    pin_mode(PIN_MIC, IN_ANALOG);
    pin_mode(PIN_BAT, IN_ANALOG);
    pin_mode(PIN_PWM, AF_2MHZ);
    pin_mode(PIN_UART_TX, AF_2MHZ);

    SPI1->CR1 = 1u << 9 | 1u << 8 | 1u << 2 | 2u << 3 | 1u << 6;     /* 9 MHz */
    USART1->CR1 = 1u << 13 | 1u << 3;

    IWDG->KR = 0x5555;
    IWDG->PR = 4;                                           /* 40 kHz / 64 */
    IWDG->RLR = 1250;                                       /* 2 seconds */
    IWDG->KR = 0xCCCC;
    hal_watchdog();

    flash_speed();
    RCC->CR |= 1u << 16;
    crystal = wait_for(&RCC->CR, 1u << 17, 1u << 17);
    if (!crystal) hal_pwm_top = 999;                        /* 64 MHz / 1000 = 64 kHz */
    irq_setup();
    hal_clock(true);
    audio_setup();
}

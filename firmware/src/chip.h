/* Register map shared by the STM32F103C8 and the CH32V203C8.
 *
 * WCH kept the STM32F103 layout for every block used here, so one map serves both chips.
 * Only the interrupt controller numbering and the SysTick timer differ (see hal.c). */
#pragma once
#include <stdint.h>

#if !defined(CHIP_STM32F103) && !defined(CHIP_CH32V203)
#error "Build with -DCHIP_STM32F103 or -DCHIP_CH32V203"
#endif

typedef volatile uint32_t reg32;

typedef struct { reg32 CR, CFGR, CIR, APB2RSTR, APB1RSTR, AHBENR, APB2ENR, APB1ENR, BDCR, CSR; } rcc_t;
typedef struct { reg32 CRL, CRH, IDR, ODR, BSRR, BRR, LCKR; } gpio_t;
typedef struct { reg32 CR1, CR2, SMCR, DIER, SR, EGR, CCMR1, CCMR2, CCER, CNT, PSC, ARR, RCR,
                 CCR1, CCR2, CCR3, CCR4, BDTR, DCR, DMAR; } tim_t;
typedef struct { reg32 SR, CR1, CR2, SMPR1, SMPR2, JOFR[4], HTR, LTR, SQR1, SQR2, SQR3, JSQR,
                 JDR[4], DR; } adc_t;
typedef struct { reg32 CR1, CR2, SR, DR; } spi_t;
typedef struct { reg32 SR, DR, BRR, CR1, CR2, CR3; } usart_t;
typedef struct { reg32 CCR, CNDTR, CPAR, CMAR, reserved; } dma_ch_t;
typedef struct { reg32 ISR, IFCR; dma_ch_t CH[7]; } dma_t;
typedef struct { reg32 ACR, KEYR, OPTKEYR, SR, CR, AR; } flash_t;
typedef struct { reg32 KR, PR, RLR, SR; } iwdg_t;

#define TIM3   ((tim_t   *)0x40000400u)
#define IWDG   ((iwdg_t  *)0x40003000u)
#define GPIO(n) ((gpio_t *)(0x40010800u + 0x400u * (n)))
#define ADC1   ((adc_t   *)0x40012400u)
#define TIM1   ((tim_t   *)0x40012C00u)
#define SPI1   ((spi_t   *)0x40013000u)
#define USART1 ((usart_t *)0x40013800u)
#define DMA1   ((dma_t   *)0x40020000u)
#define RCC    ((rcc_t   *)0x40021000u)
#define FLASHR ((flash_t *)0x40022000u)

/* 96-bit unique ID, same address on both chips. */
#define CHIP_UID ((const volatile uint32_t *)0x1FFFF7E8u)

/* Interrupt enable registers: same address, but WCH counts its 16 core vectors too. */
#define IRQ_ENABLE_REG ((reg32 *)0xE000E100u)
#define IRQ_DMA1_CH1_ST 11u

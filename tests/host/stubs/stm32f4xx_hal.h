/* Host (PC) stand-in for the STM32 HAL: just enough types and macros for shared code to compile in tests. */
#ifndef HOST_STM32F4XX_HAL_H
#define HOST_STM32F4XX_HAL_H
#include <stdint.h>
#include <stddef.h>
/* No core-coupled RAM on a PC. */
#define APP_CCMRAM __attribute__((aligned(4)))
typedef enum { HAL_OK = 0, HAL_ERROR, HAL_BUSY, HAL_TIMEOUT } HAL_StatusTypeDef;
typedef enum { GPIO_PIN_RESET = 0, GPIO_PIN_SET } GPIO_PinState;
typedef struct { uint32_t id; } GPIO_TypeDef;
typedef struct { uint32_t id; } ADC_TypeDef;
typedef struct { uint32_t id; } USART_TypeDef;
typedef struct { uint32_t id; } SPI_TypeDef;
typedef struct { uint32_t id; } TIM_TypeDef;
typedef struct { USART_TypeDef *Instance; struct { uint32_t BaudRate, WordLength, StopBits, Parity, Mode, HwFlowCtl, OverSampling; } Init; } UART_HandleTypeDef;
typedef struct { SPI_TypeDef *Instance; } SPI_HandleTypeDef;
typedef struct { ADC_TypeDef *Instance; } ADC_HandleTypeDef;
typedef struct { TIM_TypeDef *Instance; } TIM_HandleTypeDef;
typedef struct { uint32_t id; } RTC_HandleTypeDef;
typedef struct { uint32_t id; } IWDG_HandleTypeDef;
extern GPIO_TypeDef host_gpio[9];
#define GPIOA (&host_gpio[0])
#define GPIOB (&host_gpio[1])
#define GPIOC (&host_gpio[2])
#define GPIOD (&host_gpio[3])
#define GPIOE (&host_gpio[4])
#define GPIOF (&host_gpio[5])
#define GPIOG (&host_gpio[6])
#define GPIOH (&host_gpio[7])
#define GPIOI (&host_gpio[8])
#define GPIO_PIN_0 ((uint16_t)0x0001)
#define GPIO_PIN_1 ((uint16_t)0x0002)
#define GPIO_PIN_2 ((uint16_t)0x0004)
#define GPIO_PIN_3 ((uint16_t)0x0008)
#define GPIO_PIN_4 ((uint16_t)0x0010)
#define GPIO_PIN_5 ((uint16_t)0x0020)
#define GPIO_PIN_6 ((uint16_t)0x0040)
#define GPIO_PIN_7 ((uint16_t)0x0080)
#define GPIO_PIN_8 ((uint16_t)0x0100)
#define GPIO_PIN_9 ((uint16_t)0x0200)
#define GPIO_PIN_10 ((uint16_t)0x0400)
#define GPIO_PIN_11 ((uint16_t)0x0800)
#define GPIO_PIN_12 ((uint16_t)0x1000)
#define GPIO_PIN_13 ((uint16_t)0x2000)
#define GPIO_PIN_14 ((uint16_t)0x4000)
#define GPIO_PIN_15 ((uint16_t)0x8000)
uint32_t HAL_GetTick(void);
void HAL_Delay(uint32_t ms);
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint16_t pin);
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state);
/* Backup SRAM and power control (the engine keeps alarm state there across resets). */
#define __HAL_RCC_PWR_CLK_ENABLE() ((void)0)
#define __HAL_RCC_BKPSRAM_CLK_ENABLE() ((void)0)
void HAL_PWR_EnableBkUpAccess(void);
HAL_StatusTypeDef HAL_PWREx_EnableBkUpReg(void);
extern uint8_t host_bkpsram[4096];
#define BKPSRAM_BASE ((uintptr_t)host_bkpsram)
typedef struct { volatile uint32_t IMR, EMR, RTSR, FTSR, SWIER, PR; } EXTI_TypeDef;
extern EXTI_TypeDef host_exti;
#define EXTI (&host_exti)
#define __disable_irq() ((void)0)
#define __enable_irq() ((void)0)
#define __get_PRIMASK() (0U)
#define __set_PRIMASK(x) ((void)(x))
#define __DSB() ((void)0)
#define __ISB() ((void)0)
#endif

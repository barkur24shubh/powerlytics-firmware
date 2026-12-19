#pragma once
#include "stm32f4xx_hal.h"
#include "cmsis_os.h"
#include "rs485.h"
#include <stdint.h>

typedef struct {
  UART_HandleTypeDef *huart;
  rs485_t            *rs485;

  uint8_t            *rx_buf;
  uint16_t            rx_buf_size;

  volatile uint16_t   rx_len;
  osSemaphoreId_t     rx_sem;
  volatile uint8_t    last_exc;   /* exception code of the last write answered with an exception, else 0 */
} mbm_t;

/**
 * @brief Initialize Modbus master context (does not create RTOS objects).
 * @note  Call mbm_arm_rx_to_idle() once before first transaction.
 */
void mbm_init(mbm_t *m,
              UART_HandleTypeDef *huart,
              rs485_t *rs,
              uint8_t *rx_buf,
              uint16_t rx_buf_size,
              osSemaphoreId_t rx_sem);

/**
 * @brief Arm UART Receive-to-IDLE DMA for Modbus RTU.
 * @note  Aborts any existing RX to avoid HAL_BUSY and clears IDLE flag.
 */
HAL_StatusTypeDef mbm_arm_rx_to_idle(mbm_t *m);

/**
 * @brief Must be called from HAL_UARTEx_RxEventCallback to capture frame length and release semaphore.
 */
void mbm_on_rx_event(mbm_t *m, UART_HandleTypeDef *huart, uint16_t size);

/**
 * @brief Apply serial settings to the Modbus UART.
 * @note  Supports 8 data bits with parity none/even/odd and stop bits 1/2.
 *        Reinitializes the UART only when the requested settings differ.
 */
HAL_StatusTypeDef mbm_configure_serial(mbm_t *m,
                                       uint32_t baud,
                                       uint8_t data_bits,
                                       uint8_t stop_bits,
                                       uint8_t parity);

/**
 * @brief Send Modbus function 0x03 (Read Holding Registers) and parse response.
 * @param slave_id Modbus slave id
 * @param start_reg Start register address
 * @param qty Number of registers (1..125)
 * @param timeout_ms Wait timeout for response
 * @param out_regs Output array length >= qty
 * @return HAL_OK on success, HAL_TIMEOUT on timeout, HAL_ERROR on parse/CRC issues.
 */
HAL_StatusTypeDef mbm_read_holding_03(mbm_t *m,
                                     uint8_t slave_id,
                                     uint16_t start_reg,
                                     uint16_t qty,
                                     uint32_t timeout_ms,
                                     uint16_t *out_regs);

HAL_StatusTypeDef mbm_read_input_04(mbm_t *m,
                                   uint8_t slave_id,
                                   uint16_t start_reg,
                                   uint16_t qty,
                                   uint32_t timeout_ms,
                                   uint16_t *out_regs);

HAL_StatusTypeDef mbm_read_coils_01(mbm_t *m,
                                   uint8_t slave_id,
                                   uint16_t start_addr,
                                   uint16_t qty,
                                   uint32_t timeout_ms,
                                   uint16_t *out_bits);

HAL_StatusTypeDef mbm_read_discrete_inputs_02(mbm_t *m,
                                             uint8_t slave_id,
                                             uint16_t start_addr,
                                             uint16_t qty,
                                             uint32_t timeout_ms,
                                             uint16_t *out_bits);

/* Writes (functions 5, 6, 16). On an exception answer the result is HAL_ERROR and m->last_exc holds the code (1..4);
 * no answer is HAL_TIMEOUT. The reply must echo the request (address and value, or address and quantity). */
HAL_StatusTypeDef mbm_write_single_coil_05(mbm_t *m, uint8_t slave_id, uint16_t addr, uint8_t on, uint32_t timeout_ms);
HAL_StatusTypeDef mbm_write_single_reg_06(mbm_t *m, uint8_t slave_id, uint16_t addr, uint16_t value, uint32_t timeout_ms);
HAL_StatusTypeDef mbm_write_multi_regs_16(mbm_t *m, uint8_t slave_id, uint16_t addr, const uint16_t *regs, uint8_t qty, uint32_t timeout_ms);

/* Host stand-in for CMSIS-RTOS v2. */
#ifndef HOST_CMSIS_OS_H
#define HOST_CMSIS_OS_H
#include <stdint.h>
typedef void *osMutexId_t;
typedef void *osSemaphoreId_t;
typedef void *osThreadId_t;
typedef void *osMessageQueueId_t;
typedef int32_t osStatus_t;
#define osOK 0
#define osWaitForever 0xFFFFFFFFU
uint32_t osKernelGetTickCount(void);
osStatus_t osDelay(uint32_t ticks);
osStatus_t osMutexAcquire(osMutexId_t m, uint32_t timeout);
osStatus_t osMutexRelease(osMutexId_t m);
void vTaskSuspendAll(void);
long xTaskResumeAll(void);
#endif

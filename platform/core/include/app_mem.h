#ifndef APP_MEM_H
#define APP_MEM_H

/* Placement of large buffers. APP_CCMRAM puts CPU-only data in the F4's 64 KB core-coupled RAM, keeping main SRAM
 * free for DMA and FreeRTOS. A host (PC) test build defines it empty. */
#ifndef APP_CCMRAM
#define APP_CCMRAM __attribute__((section(".ccmram"), aligned(4)))
#endif

#endif /* APP_MEM_H */

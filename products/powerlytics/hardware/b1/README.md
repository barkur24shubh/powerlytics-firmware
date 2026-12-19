# Powerlytics B1 hardware

The B1 controller Powerlytics ships on: STM32F407VE main MCU, SIMCom A7670C modem, W25Q
flash, SD card, RS485, and an isolated STM32C031 that samples the ten analog inputs.

| Path | What it is |
|---|---|
| `BALCKPILL_BASED_GENERIC_GATEWAY.ioc`, `.mxproject` | The STM32CubeMX project (pins, clocks, peripherals) shared by every B1 variant |
| `Core/` | Code CubeMX generates or owns: start-up, `main.c`, interrupts, HAL MSP, USB CDC, FatFs/SD glue, `FreeRTOSConfig.h`, `stm32f4xx_hal_conf.h`, `ffconf.h` |
| `STM32F407VETX_FLASH.ld` | App linker script: the app runs from `0x08008000`, after the bootloader |
| `hardware.cmake` | How this hardware is built: MCU flags, include folders, ST SDK sources |
| `secondary-mcu/analog_acquisition_c031/` | Firmware for the STM32C031 analog front end (`make`; its SDK is `vendor/st/stm32cube-c0`) |

What differs per variant (channel counts, pins, connectivity) is in
`products/powerlytics/variants/<variant>/board_profile.h`:

| Variant | AI | DI | Relay | RS485 | Connectivity | Status |
| --- | --: | --: | --: | --: | --- | --- |
| `b1-beta-c` | 10 | 8 | 5 | 1 | Cellular | First beta board; app build fails today (power-monitor divider constants missing) |
| `b1-v4-c` | 10 | 6 | 2 | 1 | Cellular | Current board |

Planned (no variant folder yet): B1-V1-C, B1-V2-C, B1-V3-C, and the Ethernet + Wi-Fi `-E` versions.
Add one by copying a variant folder and editing its two files.

Board profiles own:

- product, variant, and hardware revision identity
- connectivity capabilities: cellular, Wi-Fi, Ethernet
- relay, digital input, analog input, and counter counts
- GPIO, ADC, UART, SPI, SDIO, flash-CS, RS485-DE, and LED mappings

Each board must define `BOARD_CONNECTIVITY_PRIMARY` to select the active
firmware backend:

```c
#define BOARD_CONNECTIVITY_PRIMARY BOARD_CONNECTIVITY_CELLULAR
```

The generic connectivity layer in `platform/comms/include/connectivity.h` is the only API the
application layer should call. Board-specific implementations live behind that
interface, for example cellular today and Ethernet/Wi-Fi later.

Application code should use logical names such as `AI_1`, `DI_1`, `RO_1`, and
common telemetry/config/event schemas. It should not depend on MCU pins such as
`PA0` or `GPIO_PIN_3` directly.

## Regenerating with STM32CubeMX

Open the `.ioc` here and generate. CubeMX keeps user code between its `USER CODE` markers in
`Core/`. It also copies the ST SDK next to the `.ioc` (`Drivers/`, `Middlewares/`): delete those
copies, the build uses `vendor/st/stm32cube-f4`. Update that folder only on purpose, as an SDK
upgrade.

## Build and flash

```sh
scripts/build.sh powerlytics b1-v4-c
scripts/flash_board.sh powerlytics b1-v4-c
```

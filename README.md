# Banana Pin Device Firmware

Firmware for Banana Pin's devices, one build target per product variant. Today it
holds one product, Powerlytics (STM32F407 gateway on the B1 hardware); other
products are added as folders under `products/`.

## Layout

| Folder | What is in it | Who uses it |
|---|---|---|
| `vendor/` | Third-party code, unchanged: ST Cube SDKs (F4 HAL/CMSIS/FreeRTOS/USB, C0 HAL), FatFs, cJSON, monocypher | Every product |
| `platform/` | Shared device firmware: core (identity, logs, health, clock, watchdog), comms (modem, MQTT, connectivity), OTA and the bootloader, I/O, Modbus, rules, runtime | Every product |
| `profiles/points/` | The generic point contract: point config, sampling, events, telemetry (the cloud's `buildWireConfig`) | Powerlytics today; SkyMetric and VidhyutMetrics next |
| `products/<product>/` | Everything that belongs to one product: `include/app_firmware.h` (identity, version), `hardware/` (CubeMX project, start-up, linker script, secondary MCU), `variants/<variant>/` (`variant.cmake`, `board_profile.h`), `release-notes/` | That product only |
| `tests/host/` | Tests that run on a PC | CI |
| `scripts/` | Build, flash, packaging, layer check | Developers, CI |

Products: Powerlytics, SkyMetric and VidhyutMetrics (all on the B1 PCB and the points profile) and a Pump It Up skeleton. Each has its own version and OTA target; a release is a tag `<product>/<variant>/v<version>`. See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the layers, interfaces, targets and release flow.

## Build

Needs CMake (3.22+) and the GNU Arm toolchain: the one bundled with STM32CubeIDE is found
automatically on macOS, or set `TOOLBIN` to the folder holding `arm-none-eabi-gcc`.

```sh
scripts/build.sh powerlytics b1-v4-c       # app + bootloader into build/powerlytics-b1-v4-c, packaged into artifacts/
scripts/build.sh skymetric b1-v4-c         # SkyMetric on the same PCB (also: vidhyut-metrics b1-v4-c)
scripts/targets.sh                          # every product variant
cmake --preset powerlytics-b1-v4-c && cmake --build --preset powerlytics-b1-v4-c   # the same, from an IDE
```

`scripts/build_board.sh b1-v4-c` still works and builds the Powerlytics variant.
Set `SOURCE_DATE_EPOCH` for a reproducible image (the firmware embeds its build date).

## Tests

```sh
tests/host/run.sh              # rules, port keys, identity, config store (power cuts), SHA-256, OTA signature,
                               # points profile golden, contract strings, release tags, unique targets
python3 scripts/check_layers.py   # no shared code includes a higher layer
python3 scripts/check_targets.py  # every OTA target unique, new ones <product>-<board>
```

CI (`.github/workflows/ci.yml`) runs both on every push and pull request, and builds every target
the change can affect (`scripts/affected_targets.sh`), twice, checking the image is reproducible.

## Local Secrets

Production MQTT credentials are not committed to Git.

To build firmware that can connect to the live broker, copy:

```sh
cp platform/comms/include/config.example.h platform/comms/include/config.local.h
```

Then edit `platform/comms/include/config.local.h` with the real APN/MQTT values. That file is ignored by Git.

## Firmware Artifacts

Compiled artifacts are intentionally not committed by default because firmware
binaries can contain embedded credentials. For release/OTA builds, generate
fresh artifacts from a clean configuration and publish them deliberately.

The artifacts currently committed under `artifacts/` were generated deliberately
from the local production config for deployment/OTA preparation.

Before publishing a new OTA version:

```sh
./scripts/set_firmware_version.sh 1.0.0 2026-08-07-stable-ist-iso8601
./scripts/flash_board.sh b1-v4-c
```

`products/powerlytics/include/app_firmware.h` is the embedded firmware identity source. The GitHub
Action validates that the uploaded OTA binary actually contains the workflow
firmware version before it publishes, so a stale binary cannot be
accidentally labelled as a newer release.

## OTA Bootloader

The device now uses a small first-stage bootloader:

- Bootloader flash: `0x08000000` to `0x08007FFF`
- Main application flash: starts at `0x08008000`
- OTA staging in W25Q flash: starts at `0x080000`
- OTA manifest in W25Q flash: starts at `0x000000`

For first provisioning, flash both images in this order:

```sh
STM32_Programmer_CLI -c port=SWD -w artifacts/bootloader/powerlytics_bootloader.elf -v
STM32_Programmer_CLI -c port=SWD -w artifacts/app/BALCKPILL_BASED_GENERIC_GATEWAY.elf -v -rst
```

For local development, use the helper so the bootloader and relocated app are
always built and flashed together:

```sh
./scripts/flash_board.sh b1-v4-c              # Powerlytics variant
./scripts/flash_board.sh powerlytics b1-v4-c  # the same, naming the product
```

OTA firmware binaries must be generated from this project after the linker
change, because the app is linked to run from `0x08008000`.

## Recent Firmware Changes

Stable `1.0.0` baseline:

- RTC timestamps are kept in IST and emitted as ISO-8601 values with `+05:30`
  so cloud event time parsing stays correct.
- Manual `RTC_CODE_TIME_*` values are entered as IST directly and applied once
  when `RTC_CODE_TIME_SET_ENABLED` is enabled.
- GSM network-time reads are removed from the RTC sync path; `gsmTs` remains
  `unknown` for schema compatibility.
- Boot logs include `time_preserved` and report RTC status from the device RTC
  instead of hardcoding it.
- Reduced OTA TCP range size and moved OTA request/header buffers out of the
  runtime task stack to improve modem download stability.
- Increased runtime task stack headroom for OTA download/install operations.
- Disabled raw AT command transcript logging by default. Terminal logs now show
  high-level events such as MQTT connected, subscribed, published, config
  applied, and GPRS connected.
- Removed full JSON/API-key payload prints from terminal debug paths.
- Disabled per-channel ADC value prints by default to keep runtime logs readable.
- Added SD-card status into cloud diagnostic log module status.
- Added embedded firmware version into cloud diagnostic logs and boot-log
  message text for easier remote traceability.
- Simplified SD-card error logs to timestamp, severity, and clear diagnostic
  message only.
- Filtered noisy transport/debug lines from SD-card logs, including AT traces,
  raw modem echoes, ADC dumps, and repeated flash-upload plumbing logs.
- Built/flashed using local IST build time for easier field debugging on
  India-only deployments.

## Debugging

The STM32CubeIDE managed project (`.project`, `.cproject`, `Debug/`) was replaced by the CMake
build, because one IDE project could only build one target. To debug, open the folder in an
editor that reads CMake presets (for example VS Code with the STM32Cube extension) and load
`build/<product>-<variant>/BALCKPILL_BASED_GENERIC_GATEWAY.elf` with ST-Link. To change pins or
clocks, open `products/powerlytics/hardware/b1/BALCKPILL_BASED_GENERIC_GATEWAY.ioc` in
STM32CubeMX (see that folder's README).

For OTA, prefer attaching signed release binaries to GitHub Releases, or force-add
a specific sanitized artifact after review.

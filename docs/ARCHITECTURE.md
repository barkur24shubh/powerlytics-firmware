# Firmware architecture

One repository builds the firmware of every Banana Pin product. A **target** is one product
variant (`powerlytics b1-v4-c`); each target has its own image, version and release. Code
shared by two or more products lives once, below the products.

```
vendor/      third-party code, unchanged
platform/    shared device firmware: every product
profiles/    reusable application models (points)
products/    one folder per product: identity, version, hardware, variants, release notes
```

## Layers

A layer may include its own headers and those of layers below it, never above:
`vendor < platform < profiles < products`. Inside `platform/`: `drivers`, `core` <
`io`, `modbus`, `rules`, `ota`, `bootloader` < `comms` < `services` < `runtime`.

`scripts/check_layers.py` enforces this in CI. No exceptions are left.

The shared layers reach the product only through two interfaces in `platform/core/include/`:

- `app_profile.h`: what the application model provides (config identity, storing and applying a
  received configuration, telemetry, events, relay and write commands). `profiles/points/` implements it.
- `app_board.h`: what the product hardware provides (USB console, SD card file system, retained RAM,
  input interrupt mask). `products/<p>/hardware/<h>/Core/Src/board_<h>.c` implements it.

Headers a product variant **supplies** through the include path:

- `board_profile.h`: the variant's pins and channel counts (`products/<p>/variants/<v>/`)
- `app_firmware.h`: the product's version, build label and OTA target (`products/<p>/include/`)
- library configuration: `FreeRTOSConfig.h`, `stm32f4xx_hal_conf.h`, `ffconf.h`, `usbd_conf.h`

| Layer | What goes here | Cloud counterpart |
|---|---|---|
| `platform/` | Identity, logs, health, clock, watchdog, modem, MQTT, OTA, bootloader, I/O drivers, Modbus, rules, the A/B config store (`app_config_store`), port keys (`DI_n`, `RO_n`) | `device-core` |
| `profiles/points/` | Point config (points, rules, slaves, reads, writes), sampling, events, telemetry | `buildWireConfig` (telemetry layer) |
| `products/<p>/` | Version and identity, hardware (CubeMX project, start-up, linker script, secondary MCU), variants, release notes, and code exactly one product needs | the product's `buildConfig` and app |

Rule: code used by two or more products goes in `platform/` or `profiles/`. A product folder holds
composition, defaults, limits, feature switches and code that exactly one product uses.

## Products

| Product | Variants | Profile | Version | OTA target | State |
|---|---|---|---|---|---|
| Powerlytics | `b1-v4-c` | points | own (`1.0.x`) | `b1-v4-c` | In the field |
| Powerlytics | `b1-beta-c` | points | same | `b1-beta-c` | Does not build (board profile incomplete) |
| SkyMetric | `b1-v4-c` | points | own (`1.0.0`) | `skymetric-b1-v4-c` | Builds; not yet on any unit |
| VidhyutMetrics | `b1-v4-c` | points | own (`1.0.0`) | `vidhyut-metrics-b1-v4-c` | Builds; not yet on any unit |
| Pump It Up | `pc1` | (pump, to come) | own (`0.1.0`) | `pumpitup-pc1` | Skeleton: hardware not in this repository |

## A product folder

```
products/powerlytics/
  include/app_firmware.h        version, build label, OTA target (from FW_TARGET)
  hardware/b1/                  B1 hardware: .ioc, Core/ (CubeMX glue, main.c, board_b1.c), linker script,
                                hardware.cmake, secondary-mcu/
  variants/b1-v4-c/             variant.cmake (hardware, board slug, SKU, OTA target, features), board_profile.h
  variants/b1-beta-c/
  release-notes/<version>.md
```

Hardware belongs to the product that designed the PCB. Another product that ships on the same PCB
names it in its `variant.cmake` (`set(FW_HARDWARE_PRODUCT powerlytics)`) and its `board_profile.h`
includes that board's profile, changing only what names the product. Nothing is copied. If the two ever
need different boards, the second product copies the hardware folder into its own at that point.

`variant.cmake` settings: `FW_HARDWARE`, `FW_HARDWARE_PRODUCT` (optional), `FW_BOARD`, `FW_BOARD_SKU`,
`FW_TARGET`, `FW_BOOT_DEFINES`, `FW_FEATURES` (optional; see `cmake/features.cmake`, today `SD_LOG`).
A `# status: broken` line keeps a variant out of CI and releases.

## Firmware targets

The OTA target is the string the bootloader verifies signatures with and the app reports as
`device_model`; a DeviceModel's `firmwareTarget` in the cloud must equal it. `scripts/check_targets.py`
(CI) requires every target to be unique and every new one to be `<product>-<board>`. Powerlytics keeps
`b1-v4-c` and `b1-beta-c` because units in the field carry them: renaming them would be a device-contract
change and a supervised re-flash of every unit, so it is not done.

## Builds, CI and releases

- `scripts/build.sh <product> <variant>` builds one target (app + bootloader) into
  `build/<product>-<variant>/` and packages `artifacts/boards/<board>/`.
- CI builds only what a change can affect (`scripts/affected_targets.sh`): a change under
  `products/<p>/` builds that product's targets and every target built on `<p>`'s hardware; a change in
  `platform/`, `profiles/`, `vendor/`, `cmake/` or the build scripts builds every target; docs and host
  tests build none. Every build runs twice to prove the image is reproducible.
- CI and releases use the pinned Arm GNU toolchain 13.3.rel1 (`scripts/install_arm_toolchain.sh`), the
  GCC of the STM32CubeIDE tools. The `-O0` app has about 4 KB left below the config sector at
  0x08060000; GCC 14 needs 4.6 KB more and does not fit, so a compiler upgrade needs `-Og` or a smaller
  image first.
- Each product has its own version in `products/<p>/include/app_firmware.h`
  (`scripts/set_firmware_version.sh <version> <label> <product>`).
- A release is a tag: `git tag <product>/<variant>/v<version>` and push it. `upload-firmware-to-r2.yml`
  checks the version matches the product's `app_firmware.h`, builds, signs for the variant's target,
  asks the product's backend which DeviceModel has that `firmwareTarget`
  (`GET /firmware/webhook/device-model`), uploads to R2 under `firmware/<deviceModelId>/<version>/` and
  registers the release as STAGED. The manual run (same inputs, device model id optional) still works.
  Backends per product come from the secrets `BACKEND_API_URL` (Powerlytics), `BACKEND_API_URL_SKYMETRIC`,
  `BACKEND_API_URL_VIDHYUT_METRICS`, `BACKEND_API_URL_PUMPITUP`.

## Phases (done 2026-12-19)

| # | Phase | Image | Device contract |
|---|---|---|---|
| 1 | Layout, CMake, CI, host test runner, layer check | App, bootloader and C031 byte-identical to the old build | No change |
| 2 | Profile interface (`app_profile.h`); logs, flash log, health and SD card into `platform/services`; rule types into `platform/rules`; points engine renamed. Golden tests of parsing, stored config, telemetry, events, rules and Modbus first | App changed, same behaviour (golden tests) | No change |
| 3 | Board interface (`app_board.h`, `board_b1.c`); no `main.h` in shared code; port keys parsed in one place; pulse inputs from `BOARD_PULSE_FIRST_DI` | App changed, same behaviour | No change |
| 4 | Feature switches; device model from `FW_TARGET`; per-product version; tag-driven release; cloud finds the DeviceModel by firmware target | App changed, same behaviour | No change |
| 5 | A/B config slot store shared in `platform/core` (`app_config_store`), points profile uses it | Bytes on flash unchanged (golden flash checksums); power-cut test added | No change |
| 6 | Unique, product-qualified firmware targets for new products, checked in CI; Powerlytics keeps its targets | No change | No change |
| 7 | SkyMetric and VidhyutMetrics on the points profile and the B1 PCB; Pump It Up skeleton | New targets | New targets only; nothing in the field changes |

Changed from the plan, on purpose, to keep every unit in the field working without a re-flash:

- No stored-config layout v6 migration (phase 5): the store was shared without changing a byte.
- No rename of the Powerlytics OTA target and no bootloader v2 (phase 6).
- `hello` does not announce product, profile and schema yet: that adds fields to a device message and
  needs the firmware owner's agreement (requested in the cloud repo's firmware register).
- No tag was pushed and no release was run as part of this rework.

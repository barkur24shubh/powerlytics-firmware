# Pump It Up

Pump It Up's controller firmware is not in this repository yet: its PCB (the cloud names the target
`pumpitup-pc1`; board drafts with an STM32G070 are in the separate `pump-it-up-hardware` repository)
has no CubeMX project here, and its application (pump run/stop, dry-run and overload
protection, schedules) is not the points profile.

What is ready for it:

- `include/app_firmware.h`: its own version, independent of the other products.
- `variants/pc1/variant.cmake`: the OTA target `pumpitup-pc1`, marked `# status: broken` so CI and the
  release workflow skip it until the hardware folder exists.

To bring it in: add `hardware/pc1/` (CubeMX project, `hardware.cmake`, linker script, `board_<x>.c`
implementing `platform/core/include/app_board.h`), a `board_profile.h` in the variant, and either use the
points profile or add `profiles/pump/` implementing `platform/core/include/app_profile.h`. Then remove the
`# status: broken` line.

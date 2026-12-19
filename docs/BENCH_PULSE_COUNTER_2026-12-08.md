# Pulse counter bench results, 2026-12-08

One B1-V4-C unit, room temperature. Signal: FT232R TXD (`0x55` stream, frequency = baud / 2) into a BC547 low-side switch (base resistor about 2.5 kΩ, no pull-up, no speed-up parts) to the input terminal, DRY mode. Hardware timer counts were read over ST-Link with temporary register setup; the shipped firmware does not use these timers.

## P1 (PE5, TIM9 channel 1, 6N137)

| Frequency | Pulses sent | Counted (3 runs) |
|---|---|---|
| 1 kHz | 1,000 | 1000, 1000, 1000 |
| 100 kHz | 60,000 | 60000, 60000, 60000 |
| 200 kHz | 60,000 | 60000, 60000, 60000 |
| 300 kHz | 60,000 | 60000, 60000, 60000 |
| 320 kHz | 60,000 | 59980, 59970, 59969 |
| 333 kHz | 60,000 | 0, 0, 0 |
| 500 kHz | 60,000 | 0, 0, 0 |
| 750 kHz | 60,000 | 0, 0, 0 |
| 1 MHz | 60,000 | 0, 0, 0 |

**1 MHz is not achieved with this setup.** The limit is between 320 and 333 kHz. Which part sets it (BC547 turn-off delay, the board's input parts, the 6N137 as wired, or the FT232R output at these baud rates) is not yet measured.

## DI_2 (PE11, TIM1 channel 2, EL817)

All pulses counted up to 14 kHz (60 s runs at 150 Hz and 1 kHz, 60,000 pulses at 5 and 10 kHz, no loss). 15 kHz and above: 1 count.

## Firmware counting (interrupts)

- 1.0.25: quiet-time debounce on a 1 ms tick; at the default 5 ms about 100 Hz.
- Uncommitted 1.0.26 (count in the interrupt when `debounceMs` is 0): about 1% lost at all rates (roughly 10 ms of every second; cause not found), some bursts up to 10%, saturates near 100 kHz.

## P2 (PB9)

No timer on PB9 can be clocked by the pin (TIM4 channel 4, TIM11 channel 1), so P2 counts by interrupt only. PE0 (TIM4 external trigger) is unused on the schematic.

## Next

Rerun P1 with a faster driver (Schottky clamp on the BC547, or a small MOSFET) to see whether the limit moves.

## 2026-12-11: FT232R loopback (TXD jumpered to RXD)

Sent `0x55` and a 0-255 pattern at 2 k to 3 Mbaud (1 kHz to 1.5 MHz square wave within a byte). Every byte came back correct at every rate, so the FT232R is not what causes the 320-333 kHz limit on P1. Above about 600 kbaud the stream has gaps between bytes (at 1 MHz it ran at about 83% of line rate), so count pulses sent, do not infer them from time. The board and the BC547 stage were not part of this test.

## 2026-12-11: IRF520 module loop (TXD -> SIG, V- -> RXD, VIN = 5 V, no external pull-up, unit not connected)

Repeating `0x55`. All bytes correct up to 38400 baud (19.2 kHz); 97.2% at 57600 (28.8 kHz); all 0x00 at 115200 (57.6 kHz); nothing received at 230400 and above. Suspected cause, not yet proven: slow rise because only the module LED path and the FT232R internal pull-up bring RXD high. Next: repeat with 1 kOhm from RXD to 5 V.

With 220 Ohm from RXD to 5 V (same wiring): all bytes correct from 300 baud to 2 Mbaud (0.15 kHz to 1 MHz); 95.3% correct at 3 Mbaud (1.5 MHz). So the earlier limit was the weak pull-up, and this module as a driver is good to 1 MHz into a 220 Ohm load. This is a byte check on an FT232R receiver, not an edge count, and says nothing yet about P1 on the board.

## 2026-12-11: P1 with the IRF520 module as driver (replaces the BC547)

Wiring: TXD (5 V) -> SIG, V- -> P1, grounds common, VIN not connected, no external pull-up. Counted by TIM9 over ST-Link with the P1 interrupt masked; registers restored afterwards. Three runs per frequency.

Every pulse counted at every step: 150 Hz (500 pulses), 1 kHz, 10 kHz, 20 kHz (up to 30,000 pulses), and 60,000 pulses at 50, 100, 150, 200, 250, 300, 320, 333, 375, 500, 750 kHz and 1 MHz. A single set of runs at 1.5 MHz was also exact.

So the 320-333 kHz limit measured on 2026-12-08 came from the BC547 stage, not from the P1 input or the 6N137. Limits of this result: hardware timer only (firmware does not use it), one unit, room temperature, short bursts; above about 300 kHz the FT232R stream has gaps between bytes (five pulses per byte are at the stated rate), so a continuous gapless signal that fast is not yet tested.

Repeat at 1.5 MHz, ten more runs of 60,000 pulses: all exact.

## 2026-12-11: P2 with the IRF520 module, counted by the unit's current firmware (reports 1.0.25)

0xF0 square wave (one pulse per byte), DRY mode, two runs per frequency, count read from g_app_pulse (0x20008904 in this image).

- debounce 5000 us (default): 30 and 50 Hz exact; 80 Hz 231 and 240 of 240; 100, 120, 150 Hz about nothing (0-2).
- debounce 0 (set over SWD, restored to 5000): 100 and 200 Hz exact; 400 Hz 1188/1200; 500 Hz about 96%; 700 Hz about 43%; 1 and 2 kHz about 2%.

This is the 1 ms tick filter, not the hardware limit. The P2 interrupt limit needs a build that counts in the interrupt (uncommitted 1.0.26). The test pulses were added to the bench unit's stored P2 total.

## 2026-12-11: P1 on current firmware, IRF520 driver, user's config deployed (1 s interval)

1 MHz, 10,000,000 pulses, debounce 5 ms: count stayed 0. 50 Hz (0xF0 at 500 baud), 3,000 pulses over 60 s: count 6 -> 2956, so 2,950 counted (50 short, 1.7%). Cause of the shortfall not known; the earlier P2 run at 50 Hz was exact but only 150 pulses long.

P1 sweep, 20 s per step, same setup (debounce 5 ms at 80 Hz, 0 from 100 Hz, restored to 5 ms): 80 Hz 95.9%; 100 Hz 99.2%; 200 Hz 99.2%; 300 Hz 98.9%; 400 Hz 98.0%; 500 Hz 95.4%; 700 Hz 42.5%. P1 total 2956 -> 39697.

## 2026-12-11: firmware 1.0.26 with TIM9 counting P1 (debounce 0), flashed on the bench unit

IRF520 module driver, DRY mode, count read from g_app_pulse. Exact at 150 Hz, 1, 10, 50, 100, 200, 333, 500, 750 kHz, 1 and 1.5 MHz (up to 5,000,000 pulses per step); five more runs of 3,000,000 at 1.5 MHz exact; release edge at 1 MHz exact; both edges exactly double. Debounce was set to 0 over SWD and restored to 5 ms; a saved configuration overrides it at startup.

Input filter: IC1F=3 (about 48 ns) counted nothing at 1 MHz and above, IC1F=2 lost 62% at 1.5 MHz, IC1F=1 (about 12 ns) and 0 were exact. The firmware uses 1. The narrow half of the signal at PE5 is therefore only tens of ns at 1.5 MHz, so the margin is small.

Previous app image of this unit: saved to the session scratchpad as app_before_1026.bin (not durable); it was a local build of commit fb0b836 (1.0.25).

## 2026-12-11: site-like cases on P1, firmware 1.0.26

- Debounce 5 ms: 120 pulses at 2 Hz (about 100 ms wide) exact; 40 pulses with random 0.2-3 s gaps exact; 60 s idle, 0 false counts; emulated bouncing contact, 100 operations, counted 104 (cause not established: filter or software-timed source).
- Debounce 0: 30 and 100 Hz for 60 s, 1 kHz for 30 s, 20 start/stop bursts 20 Hz-5 kHz: all exact.
- Restart (software reset over ST-Link, not a power cut): 15 s after the last pulse nothing lost; about 1 s after 200 pulses 196 lost; during a 100 Hz stream 12.0, 13.3 and 11.6 s of signal lost (3 trials). Fits up to 10 s since the last save plus the time to boot.

## 2026-12-11: production fixes in 1.0.26 and final P1 qualification

Fixes: (1) filter decides on the next edge as well as in the tick, tick/interrupt race and 25 s clock wrap removed, EXTI9_5 at priority 1; (2) counter starts first thing at boot with the last settings; (3) totals and settings copied to backup SRAM every ms; (4) pin interrupt paused after 50 edges per ms.

Results, one B1-V4-C, DRY, IRF520 module:
- 0 ms: exact at 150 Hz, 10, 100, 500 kHz, 1 and 1.5 MHz (up to 5M pulses); 300,000 pulses over 5 min at 1 kHz exact.
- 5 ms: 30 Hz 120 s and 20 Hz 300 s exact; 500 solid 45 ms pulses exact; 200 bouncing operations exact; 120 s idle 0. 200 pulses made of three bytes with 3.3 ms breaks counted 203 (breaks close to the filter time). At 50 and 80 Hz about 1% still lost: pin edges are sometimes timed up to 10 ms late, cause not found.
- 500 kHz into the 5 ms filter: 0 counted, interrupt paused 10,922 times, normal counting right after.
- Software reset during 100 Hz at 0 ms: 133-134 pulses lost (about 1.3 s), 3 trials; before these fixes about 12 s.

Not tested: real power cut, config deploy or OTA while counting, second unit, long cable, temperature, EMI, a real meter, gapless signal above 300 kHz, WET mode. P2 not requalified (to be moved to a hardware counter).

## 2026-12-12: hardware glitch filter (`filterUs`) and counter limit

- P1 glitch filter now uses TIM9's input filter (timer clock 16 MHz): 0.125 us default, up to 64 us, rounded up to a timer step. A software version tried first counted only 95% of 10 kHz pulses with a 20 us filter and was dropped.
- WET rig (two 5.1k, 28 V), 8 us filter: exact at 1, 10, 30, 50 kHz; 60 kHz 238,030 of 600,000; 100 kHz none. Default filter: 3,000,000 of 3,000,000 at 300 kHz.
- Adapter driving U39 pin 6 directly (counter only, isolator not in the path), default filter: exact at 1 kHz, 100 kHz, 300 kHz, 500 kHz, 750 kHz, 1 MHz and 1.5 MHz (7,500,000 of 7,500,000). 1.5 MHz is the adapter's limit. The 30 s run was not completed.
- Not tested: `filterUs` delivered in a real device config, P2, power cut, real sensor and long cable.

## 2026-12-12: P2 moved to PE11 and counted by TIM1 (firmware build `2026-12-12-p2-tim1`, flashed)

- Rework: lift pin 4 of `U16` (DI_2's EL817), wire `U40` pin 6 to that pad (net `DI_2`, PE11, chip pin 42). PB9 stays connected and unused.
- `debounceMs: 0` on `DI_8`, or `filterUs`, now counts P2 in TIM1 channel 2. With a debounce time it counts in the EXTI15_10 interrupt, at the digital inputs' priority (6), not above the RTOS as P1 does.
- `DI_2` is no longer an input of its own; its report follows the P2 signal.
- Wet mode on P2 needs the same input rework as P1 (cut `U40` pins 2 and 3, signal to pin 2, pin 3 to `D_GND`).

### Results (2026-12-13)

- Wire had first landed on `DI_3` (PE12); it belongs on `DI_2`'s track (`R44`, MCU pin 42).
- `debounceMs: 0` (TIM1): exact at 120 Hz to 300 kHz, up to 3,000,000 pulses, no difference.
- `debounceMs: 5` (interrupt), 30 Hz square wave: **loses pulses**, 1 to 8 per 600. All edges reach the interrupt; raising EXTI15_10 to priority 1 did not clearly help. Cause not found. Not yet compared with P1.
- P1 counting not re-tested on this build (timer registers checked only).
- P2 limit, wet wiring as reported by the product owner (stored input mode read DRY), USB-TTL and MOSFET module, debounce 0, 3,000,000 pulses per step: exact at 300, 320 and 333 kHz; 375 kHz 2,999,684 (316 short); 500 kHz, 750 kHz, 1 MHz and 1.5 MHz counted nothing.
- Repeated after the device setting was changed to wet (input mode 0): exact at 1, 100, 300 and 333 kHz; 375 kHz 2,999,252 of 3,000,000.

## 2026-12-13: debounce counting moved from pin interrupts to DMA sampling (build `2026-12-13-pulse-dma`)

- Cause of the loss: interrupt timing. With P1 and P2 fed the same signal, both lost the same amount (30 of 3,000 at 50 Hz, 42 of 3,600 at 60 Hz, 5 ms debounce) and the interrupt saw 4 to 5 fewer edges than were sent; hardware counting of the same signal was exact. What blocks the interrupts was not identified.
- Fix: TIM8 CH1 makes DMA2 stream 2 copy `GPIOE->IDR` into a 2048-sample ring at 10 kHz; the 1 ms tick filters the samples. No pin interrupts for pulses. Limit: a tick held off more than 204 ms would lose samples.
- After the fix: 50 Hz 3,000 of 3,000 and 60 Hz 3,600 of 3,600 on both, all edges seen.
- P1 and P2 joined, debounce 0: both exact up to 280 kHz; P2 stops near 300 kHz, P1 near 320 kHz (P2 alone was exact to 333 kHz).


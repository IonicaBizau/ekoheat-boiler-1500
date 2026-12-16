# Changelog

## 2026-11-16 — Larger temperature images

- Added `update-v1.72-no-clock-big-temp/` and `update-v1.73-no-clock-big-temp/`: the marked clock-only change plus a larger boiler-temperature readout (font 5, 17 px, instead of font 2, 11 px). Info reads `nc big-temp`.
- Added `analysis/tools/patch_big_temp.py`; `patch_no_clock_marked.py` now exposes its build steps for reuse, with unchanged output.
- Emulator: `--adc-at T,CH=VALUE` changes a sensor reading mid-run, and `EKOEMU_BREAK=0xADDR` logs registers and the string at R12 whenever that address runs.

## 2026-11-16 — Emulator and marked clock-only images

- Added `emulator/`: a macOS emulator that runs the DTX9003 firmware images and shows the real touchscreen UI (AVR32 via Ghidra SLEIGH, FreeRTOS interrupts, SSD1963 display, AR1020 touch, SST settings flash, SPI clock chip).
- Fixed three upstream Ghidra AVR32 spec bugs (`BFINS`, one-operand `CPC`, `ADC` flags); the existing decompiled C predates these fixes.
- Confirmed under emulation that the clock-only patch keeps the main screen while original 1.73 switches to the idle clock, and that v2.42 never ran on the boiler.
- Added marked clock-only images for 1.72 and 1.73 whose Info line reads `no-clock`, so an update's success is visible on the controller.

## 2026-11-10 — Four-variant cleanup

- Kept original 1.72 and 1.73 plus one clock-only derivative of each.
- Removed experimental v2.42, v2.73, and v1.72.42 packages and their generators from the active file set. Their earlier state is available in Git history at commit 66346a7.
- Recorded the controller update sequence and its unresolved version/clock mismatch in [the firmware story](docs/firmware-story.md).

Earlier exploratory changes remain in Git history. The current clock-only images retain their source versions and licenses.

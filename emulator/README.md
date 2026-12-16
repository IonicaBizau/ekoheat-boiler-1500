# DTX9003 emulator

`ekoemu` runs the controller firmware images from this repository on macOS and shows the real touchscreen UI in a window. It executes the vendor's own AVR32 code (FreeRTOS, menus, drawing, idle clock), with simulated hardware around it.

![Main screen under emulation](../media/emulator-main.png)

## Build

Needs the Xcode command-line tools, SDL2 (`brew install sdl2`) and Ghidra's native decompiler sources in `analysis/ghidra/native-src` (Apache-2.0, not committed; copy them from Ghidra's `Ghidra/Features/Decompiler/src/decompile/cpp`).

    make -C emulator

This builds the SLEIGH compiler, compiles the AVR32 spec in `emulator/spec/` and links `emulator/ekoemu`.

## Run

From the repository root:

    emulator/ekoemu                                         # original 1.73
    emulator/ekoemu --image update-v1.73-no-clock/DTX9003.uc3
    emulator/ekoemu --image "DTX9003 v1.72/DTX9003.uc3" --state emulator/state-172

On first start the firmware asks for touchscreen calibration: click the green target in each corner, then the one in the centre. Settings and calibration are kept in `--state` (default `emulator/state/`); delete that folder to start fresh. Keep a separate state folder per firmware version.

| Key | Action |
| --- | --- |
| F | toggle ×20 fast-forward (useful to reach the 4-minute idle clock) |
| S | save a screenshot (`ekoemu-N.png`) |
| Q / Esc | quit |

Headless runs are handy for tests:

    emulator/ekoemu --headless --run-seconds 300 --screenshot idle.png
    emulator/ekoemu --headless --run-seconds 12 --tap 8,290,197 --screenshot info.png

`--tap T,X,Y` touches screen point (X,Y) at emulated second T. `--adc CH=VALUE` sets a raw 10-bit sensor reading, and `--adc-at T,CH=VALUE` changes one at emulated second T. Channel 2 is the boiler temperature (512 shows 25.0 °C; lower values are hotter).

## What is emulated

| Part | Model |
| --- | --- |
| CPU | AVR32A via Ghidra SLEIGH p-code, with interrupts, `SCALL`/`RETS`/`RETE`, COUNT/COMPARE tick |
| Display | SSD1963 command/data port at `0xC0000000`/`0xC0080000`, 320×240 RGB565; backlight from the PWM duty |
| Touch | AR1020 on SPI1 chip-select 2, data-ready on PA10; mouse clicks become touch reports |
| Settings | SST25 serial flash on SPI1 chip-select 1, saved to `state/spiflash.bin` |
| Clock | DS1390-style SPI RTC on chip-select 3, following the Mac's local time |
| Other | Interrupt controller, power manager, flash controller and user page, timers, internal RTC, ADC, USARTs |

Not emulated: the burner and boiler. Sensor readings are fixed placeholders, there is no main-board traffic on the serial ports, and outputs (auger, fan, igniter) go nowhere. Pressing Start therefore exercises the UI and control logic against fake inputs, not a real fire.

## Spec fixes

Upstream Ghidra's AVR32 spec has bugs that crash this firmware. `emulator/spec/` fixes them (marked `ekoemu fix`/`upstream bug`):

- `BFINS` shifted the inserted field by its length instead of its offset.
- One-operand `CPC Rd` always cleared C and V, breaking 64-bit comparisons.
- `ADC` did not update the flags.

The decompiled C in `analysis/` was produced with the unfixed spec, so treat code involving these instructions there with care.

## Debugging

`--verbose` reports peripheral accesses and once-per-second status. `--profile` prints the hottest instruction addresses. `EKOEMU_SPILOG=1` logs SPI traffic, and `EKOEMU_WATCH=0xADDR` logs writes to an address. `EKOEMU_BREAK=0xADDR` logs registers each time that instruction runs, plus the string R12 points to (for example `0x80055CF8`, the 1.72 text renderer). When the CPU halts, the last 80 instructions are dumped.

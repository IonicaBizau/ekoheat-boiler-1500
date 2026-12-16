![Illustrated Ekoheat 1500 boiler and awake display](media/header.svg)

# 🔥 Ekoheat 1500

![Firmware 1.72 and 1.73](https://img.shields.io/badge/firmware-1.72%20%7C%201.73-f3a34a)
![Eight active variants](https://img.shields.io/badge/active%20variants-8-57b894)
![Emulator](https://img.shields.io/badge/emulator-macOS-8a6bd1)
![Static verification](https://img.shields.io/badge/verification-static%20bytes-6b8eaa)

Firmware research, controller notes, and a small display change for the Ekoheat 1500 pellet boiler. The goal is simple: **keep the normal screen visible instead of switching to the idle clock**.

## 🧭 Start here

| I want to… | Read |
| --- | --- |
| Understand startup, buttons, menus, and alarms | [Alternative controller guide](docs/controller-guide.md) |
| Step up from firmware 1.72 to 1.73 | [Firmware step-up path](docs/updating-firmware.md#stepping-up-from-172-to-173) |
| Prepare a USB update and check settings afterward | [Firmware update guide](docs/updating-firmware.md) |
| Follow what happened during the update attempts | [Firmware story](docs/firmware-story.md) |
| Run the controller UI on a Mac | [Run the emulator](#-run-the-controller-on-a-mac) · [Emulator details](emulator/README.md) |
| Explore the binary findings | [Analysis index](analysis/README.md) · [1.72/1.73 comparison](analysis/v1.73/comparison.md) |

## 🚀 Starting up, step by step

1. **Before power-up:** confirm the heating circuit is filled and bled, the electrical connection is earthed, the flue and fuel feed are correctly installed, and the hopper contains suitable pellets. The [controller guide](docs/controller-guide.md#before-the-first-start) explains the checks from both manuals.
2. **On the first screen:** open **Info** and confirm the selected model is **Ekoheat 1500**. Set date and time if scheduling will be used.
3. **Before the first Start:** prime and calibrate the external auger. The guide walks through **Manual start**, the **200-dose test**, weighing the pellets, and entering the measured amount in [feed-auger calibration](docs/controller-guide.md#feed-auger-calibration-buttons).
4. **Press Start:** the controller feeds pellets, ignites them, checks the flame, waits through stabilization, and ramps toward normal running. See [what happens after Start](docs/controller-guide.md#what-happens-after-start) for the three-attempt and flame-detection details.
5. **To finish:** press **Stop** and allow the normal shutdown to complete before maintenance or a firmware update.

For the firmware **1.72 → 1.73 step-up**, including where the clock-only image fits, see the [step-up path](docs/updating-firmware.md#stepping-up-from-172-to-173).

## 🧩 Eight firmware variants

Each folder contains an image named **DTX9003.uc3** and its matching **license.key**. Choose one pair at a time for a USB update.

| Source release | Original 📦 | Clock-only 🌿 | Clock-only + Info marker 🏷️ | Clock-only + big temperature 🌡️ |
| --- | --- | --- | --- | --- |
| **1.72** | [Original 1.72](DTX9003%20v1.72/) | [1.72, no clock](update-v1.72-no-clock/) | [1.72, no clock, marked](update-v1.72-no-clock-marked/) | [1.72, no clock, big temp](update-v1.72-no-clock-big-temp/) |
| **1.73** | [Original 1.73](DTX9003%20v1.73/) | [1.73, no clock](update-v1.73-no-clock/) | [1.73, no clock, marked](update-v1.73-no-clock-marked/) | [1.73, no clock, big temp](update-v1.73-no-clock-big-temp/) |
| Info shows | `v1.7x  <build date>` | `v1.7x  <build date>` (same as original) | **`v1.7x  no-clock`** | **`v1.7x  nc big-temp`** |

The clock-only images change one idle-expiry instruction and the required payload CRC32. The **marked** images make the same change and also replace the build-date text shown on Info with `no-clock`, so Info tells you which image is running. The **big-temp** images are the marked change plus a larger boiler-temperature readout on the main screen (17 px font instead of 11 px), with Info reading `nc big-temp`. Version numbers, motor, startup, and license bytes stay matched to their original release. See the [clock-only notes](analysis/patched/README.md) for exact hashes and offsets.

> [!TIP]
> For a real update, prefer a **marked** pair: if Info afterwards shows `no-clock`, the patched image is installed; if it still shows the original date, the update did not take. With the unmarked pairs, Info looks identical to the original.

> [!IMPORTANT]
> The files pass offline byte checks and run correctly in the [emulator](emulator/README.md), but the controller's USB updater and license check are not in these files, so acceptance by the real boiler is still unproven.

## 🕰️ What the controller showed

An earlier v2.42 experiment tried to change the Info label as well as the clock behavior. After official 1.73 was installed, two v2.42 attempts left Info showing **1.73**, while the clock later **seemed to stay away**. The exact installed image and persistence after a normal restart remain unconfirmed. The v2.42 package and older motor/startup experiments are kept in Git history. The [full story](docs/firmware-story.md) records each observation.

Under emulation, original 1.73 dims to the idle clock after four minutes and the clock-only 1.73 stays on the main screen, so the patch logic works. v2.42 replaced the very text Info displays, so Info still reading 1.73 means v2.42 never ran on the boiler. The open question is installation, not the patch.

## 💻 Run the controller on a Mac

The [emulator](emulator/README.md) runs the real firmware images and shows the touchscreen UI in a window. One-time setup (Xcode command-line tools and Homebrew):

    brew install sdl2
    make -C emulator

Then, from the repository root:

    emulator/ekoemu                                                   # original 1.73
    emulator/ekoemu --image update-v1.73-no-clock-marked/DTX9003.uc3 --state emulator/state-marked
    emulator/ekoemu --image "DTX9003 v1.72/DTX9003.uc3" --state emulator/state-172

Click to touch the screen. **F** fast-forwards ×20 (to reach the four-minute idle clock), **S** saves a screenshot, **Q** quits. On a first start the firmware asks for touchscreen calibration: click the four corner targets, then the centre one. Each `--state` folder keeps its own settings; use one per firmware version.

![Main screen under emulation](media/emulator-main.png)

## 🔬 Rebuild and verify

From the repository root, Python 3 runs the current build and verification tools:

    python3 analysis/tools/patch_v172_no_clock.py
    python3 analysis/tools/verify_v172_no_clock.py
    python3 analysis/tools/patch_v173_no_clock.py
    python3 analysis/tools/verify_v173_no_clock.py
    python3 analysis/tools/patch_no_clock_marked.py
    python3 analysis/tools/patch_big_temp.py

These commands create local files and check their bytes; they do not update the boiler. The [analysis notes](analysis/README.md) explain the firmware wrapper and address mapping.

## 📚 More

[Manuals and references](docs/README.md) · [Startup-failure analysis](analysis/startup-failure.md) · [Changelog](CHANGELOG.md) · [Contributing](CONTRIBUTING.md) · [Third-party materials](THIRD_PARTY.md)

# Clock-only derivatives

Six derivatives remain:

| Source | Build notes | USB-ready pair |
| --- | --- | --- |
| Original 1.72 | [1.72 clock-only notes](v1.72-no-clock/README.md) | [update-v1.72-no-clock](../../update-v1.72-no-clock/) |
| Original 1.73 | [1.73 clock-only notes](v1.73-no-clock/README.md) | [update-v1.73-no-clock](../../update-v1.73-no-clock/) |
| Original 1.72 | [Marked notes](#marked-clock-only-images) | [update-v1.72-no-clock-marked](../../update-v1.72-no-clock-marked/) |
| Original 1.73 | [Marked notes](#marked-clock-only-images) | [update-v1.73-no-clock-marked](../../update-v1.73-no-clock-marked/) |
| Original 1.72 | [Big-temperature notes](#larger-temperature-images) | [update-v1.72-no-clock-big-temp](../../update-v1.72-no-clock-big-temp/) |
| Original 1.73 | [Big-temperature notes](#larger-temperature-images) | [update-v1.73-no-clock-big-temp](../../update-v1.73-no-clock-big-temp/) |

Each USB-ready folder contains only DTX9003.uc3 and its source-matched license.key. The unmarked pairs retain the original Info version and date.

## Marked clock-only images

Built by `python3 analysis/tools/patch_no_clock_marked.py`. Each makes the same idle-expiry change as the unmarked build and replaces the Info build-date string, which is a `%s` argument used only by the Info `sprintf`, with `no-clock` (NUL-padded in the same 12-byte slot). The numeric version arguments are unchanged, so Info reads `v1.72  no-clock` or `v1.73  no-clock`. The script checks the source hashes, the instruction and string context, that the date string has exactly one literal-pool reference, and that only the instruction, string and CRC bytes differ (17 bytes).

| Field | 1.72 marked | 1.73 marked |
| --- | --- | --- |
| Firmware SHA-256 | d0b2817cfd0936340c248cabd47c58d7b0e4a52d8e96c362e4351fb60cf45ba0 | d3ef5e237884cfafbb18bd688816b0fcf8d6e8268151adc845e6306e8c574989 |
| Idle instruction | file 0x397D: 30 08 → 36 48 | file 0x3AA7: 30 08 → 36 48 |
| Date string | file 0xCCD5 (0x80014CBC), `Dec  3 2014` → `no-clock` | file 0xD159 (0x80015140), `Jul 13 2016` → `no-clock` |
| Payload CRC32 | BD88801C | 8226C2C6 |
| License | original 1.72 (`29 0A`) | original 1.73 (`34 1C`) |

In the [emulator](../../emulator/README.md), the marked 1.73 image shows `v1.73  no-clock` on Info and stays on the main screen past the idle timeout. Controller acceptance is unverified. The [firmware story](../../docs/firmware-story.md) records the controller observations and retired v2.42 experiment.

## Larger-temperature images

Built by `python3 analysis/tools/patch_big_temp.py`. Each is the marked clock-only image with the Info marker `nc big-temp` (11 characters, the size of the date slot), plus a larger boiler-temperature readout on the main screen.

The temperature is a value-text widget (type 8) in the main-screen resource (screen 21) and in its values-only twin (screen 30). Its record is `08 50 03 42 20 00 08 00 | width | 00 00 | x | y | font | variable`, with little-endian 16-bit fields. Two bytes change in each copy:

- **Font** `FF` → `04`. `FF` keeps the default font 2 (11 px). The parser at `0x8005AE80` (1.72) stores the byte + 1, so `04` selects font 5 (17 px), the font used for "Stopped". Of the fonts in the table at `0x80069278`, only fonts 0–3 and 5 cover the degree sign `0xB0`, and font 5 is the largest of those.
- **Clear width** 43 → 54 px. Before redrawing, the firmware erases `x … x + width − 1` at the text's height. With the larger font, three-digit values run past 43 px and left stale pixels. 54 px ends just before the DHW box at x = 212.

| Field | 1.72 big-temp | 1.73 big-temp |
| --- | --- | --- |
| Firmware SHA-256 | 2e0fb43e0a5b1d59b50a071a8205275d114a966afd32e6018a7193660ca359c6 | 3e70267fd4a9653d730d5b8cc6a8abba512a979479a19deaf3d6cf60d6509b8b |
| Widget records | 0x8002DB8B, 0x8002DE40 (variable 0x14) | 0x8002E57F, 0x8002E834 (variable 0x15) |
| Payload CRC32 | 5E66AD74 | 75D9FBFC |
| License | original 1.72 | original 1.73 |

The script checks that these two records are the only copies of the widget, and that only the marked-build bytes, the four widget bytes and the CRC differ (21 bytes). In the emulator, both images show the larger temperature, Info reads `v1.7x  nc big-temp`, and the text redraws cleanly while the sensor sweeps from 147 °C to −41 °C (`--adc-at`). Controller acceptance is unverified.

![Larger temperature under emulation](../../media/emulator-big-temp.png)

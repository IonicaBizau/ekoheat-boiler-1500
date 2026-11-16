# Clock-only derivatives

Four derivatives remain:

| Source | Build notes | USB-ready pair |
| --- | --- | --- |
| Original 1.72 | [1.72 clock-only notes](v1.72-no-clock/README.md) | [update-v1.72-no-clock](../../update-v1.72-no-clock/) |
| Original 1.73 | [1.73 clock-only notes](v1.73-no-clock/README.md) | [update-v1.73-no-clock](../../update-v1.73-no-clock/) |
| Original 1.72 | [Marked notes](#marked-clock-only-images) | [update-v1.72-no-clock-marked](../../update-v1.72-no-clock-marked/) |
| Original 1.73 | [Marked notes](#marked-clock-only-images) | [update-v1.73-no-clock-marked](../../update-v1.73-no-clock-marked/) |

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

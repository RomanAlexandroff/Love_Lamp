# Love Lamp firmware

Arduino firmware for the Seeed XIAO ESP32-S3 lamp. It combines two-channel
lighting, touch gestures, a repeating incoming-message animation, Telegram,
Wi-Fi setup, and GitHub-hosted OTA updates.

## Project layout

- [`src/`](src) contains all firmware source files; it intentionally has no
  source subdirectories.
- [`ota/manifest.json`](ota/manifest.json) is this repository's public OTA
  manifest. Updates are disabled until a release asset has been published.
- `src/src.ino` is the Arduino sketch entry point.

Project-owned identifiers and source filenames use `snake_case`; Arduino and
library API names retain their required spelling.
Module functions use a procedural, C-style interface declared in
[`src/firmware.h`](src/firmware.h). [`src/config.h`](src/config.h) keeps
hardware and timing constants separate. There are no project-defined manager
classes; the remaining objects are instances of Arduino/ESP32 library APIs.
Ternary conditional operators are not used; use explicit `if`/`else` branches.
Declare local variables at the start of each function, then assign values
separately before use.
Enclose every expression in a `return` statement in parentheses.

## Build

Use the Arduino ESP32 Core **3.3.12**, Arduino CLI, and the XIAO ESP32-S3 board
definition. Install the sketch dependencies and compile:

```sh
arduino-cli core install esp32:esp32@3.3.12
arduino-cli lib install ArduinoJson@7.4.3
arduino-cli compile --profile default src
```

Select the board's **8 MB Default with SPIFFS** partition scheme when uploading.
That scheme provides two 3.19 MiB OTA application slots and `otadata`; the
ESP32-S3 Arduino Core 3.3.12 build configuration enables app rollback. Do not
select a no-OTA partition scheme. The resulting firmware must fit in one app
slot.

The firmware uses the ESP32 Arduino Core's built-in TLS CA bundle for Telegram,
the manifest, and release downloads. It does not use `setInsecure()`.
After Wi-Fi association it synchronizes the clock with NTP before making
certificate-validated HTTPS requests. Wi-Fi modem sleep and deep sleep are
enabled.

## Current hardware and configuration gates

The code is a buildable baseline, not a claim that the lamp wiring has already
been electrically validated. In [`src/config.h`](src/config.h), D0/D1/D4 are
provisional GPIO choices for warm LED, cold LED, and touch respectively. Verify
the LED PCB connections, MOSFET gate levels/current, the original touch IC
isolation, and touch-sensor signal polarity before connecting the controller.
The current touch threshold and 900 ms long-touch threshold also require
measurement on the assembled lamp.

For a standalone XIAO test, connect a touch electrode to D4. Touch gestures
are reported on Serial; short touches also report the selected lamp mode.
D0 and D1 drive the lamp channels, not the XIAO's onboard LED.
The startup touch baseline and activation threshold are logged for calibration.
For touch troubleshooting, `touch_debug_logging` in `src/config.h` enables
raw readings, the current baseline and threshold, and the detected state every
250 ms while awake. It is currently enabled; set it to `false` after testing.
Start the lamp without touching the electrode, then record several seconds
untouched, during a five-second hold, and after release. These logs are not
continuous during deep sleep.

Battery monitoring uses the sign's five-sample, 12-bit ADC approach, at
100 ms intervals and 12 dB attenuation. ADC1 channel 5 is XIAO D5 (GPIO6);
its averaged raw count is not millivolts or a percentage, and must be
calibrated for the sensing circuit. Battery readings do not gate provisioning.
The XIAO ESP32-S3 BAT pad is not internally connected to this ADC.
An unconnected D5 can float and produce a misleading reading; a 4.2 V battery
must not be connected directly to a GPIO. The XIAO's onboard charger must not
be used in parallel with the lamp's existing charger.

When the lamp is off and the communication animation is inactive, the firmware
waits for network work to finish, then sleeps with touch and timer wake enabled.
The timer schedules the next Telegram check approximately 10 minutes after the
last attempt. It stays awake while the lamp is lit, an animation runs, the
setup portal is active, or OTA work is pending. Lamp mode, animation state and
configuration are retained in NVS; the touch baseline and OTA schedule use
RTC memory across deep sleep.

Touch wake reuses the saved untouched baseline and treats a wake-triggering
touch as already pressed. Its duration includes Arduino startup time, but not
the entire ROM/bootloader wake time. Consequently the gesture boundaries and
wake sensitivity must be measured and calibrated on the assembled device.

## First-time setup

Hold the touch surface for at least five seconds in any lamp mode to open
the **White Love Lamp** Wi-Fi network. Two fast cold-light flashes confirm
that it started. Connect without a password; only one device can connect at
a time. If the setup page does not open automatically, visit `http://192.168.4.1/`.
The portal accepts Wi-Fi credentials, a dedicated Telegram bot token, and the
permitted chat ID. Select **Save and exit** or **Cancel** to close it. It also
closes if no device connects within two minutes, or when the connected device
disconnects. Provisioning never starts automatically and does not depend on
the battery reading.

The setup network is open and unencrypted. Anyone nearby can connect first and
access the portal or observe credentials entered there; use it in a trusted
place and do not add real credentials to the repository.

After provisioning, a Telegram `message` from the configured chat starts the
light cycle. A short touch cancels it; a long touch cancels it and attempts to
send a randomly selected Czech affectionate reply. A short touch also queues
"Your sign of affection has been noticed" for the configured Telegram chat.
If offline, the confirmation is retained and retried when connectivity returns.
During each one-minute
illuminated phase, both channels smoothly vary in brightness and color mix
using randomized 2-8 second transitions. Each phase is followed by two minutes
of darkness; the cycle ends after 12 hours or a touch.

A long touch released before five seconds retains the reply behavior; a
five-second hold opens provisioning without sending a reply or changing the
lamp mode. A successfully sent reply produces two warm brightness pulses. An offline or
failed initial attempt produces three brief cold pulses; retry failures do not
repeat the warning. A queued reply that is eventually sent produces the
success animation. The preceding lamp mode or incoming animation resumes
after feedback. These animations use 5 kHz PWM on the warm and cold GPIOs;
normal lamp modes remain at full brightness. PWM and touch behavior must be
checked on the actual lamp.

`/ota` queues an immediate
update check, deferred until the communication animation is inactive. OTA
checks report their status to the configured Telegram chat on a best-effort
basis; the installed message precedes reboot and is not proof of a healthy
boot. A short touch in normal operation
cycles warm, cold, mixed, and off. Telegram polling is currently once every
10 minutes while awake. After its first initialization, the lamp resumes
polling from its saved update offset when connectivity returns. Telegram
requests and OTA downloads run on worker tasks, so network
timeouts do not block touch sampling or animation timing in the Arduino loop.
The active-cycle flag and synchronized start time are stored in NVS so the
12-hour limit and current animation phase can be restored after a reboot. If
the clock cannot be synchronized after a reboot, the cycle runs from the boot
time until NTP becomes available; exact elapsed time across a fully powered-off
interval cannot be known without an external clock source.

## OTA and rollback

OTA checks the repository manifest and requires an HTTPS URL, exact image size,
SHA-256 match, and sufficient inactive-slot space before installation. The
manifest currently has `enabled: false`; it must remain disabled until a
firmware release asset has been published and its version, URL, byte size, and
SHA-256 digest are filled in. Use a monotonically increasing `major.minor.patch`
version in [`src/config.h`](src/config.h) and the manifest. The bootloader marks
the new app pending verification; local configuration, touch, and LED startup
must pass before the firmware calls `esp_ota_mark_app_valid_cancel_rollback()`.
Wi-Fi and Telegram availability are intentionally not part of this health
decision.
The sketch overrides Arduino Core's weak `verifyRollbackLater()` hook so the
core does not auto-confirm the image before these local checks run.

### Firmware Release Manager

Install `git`, `gh`, Python 3, Arduino CLI and the build dependencies above;
authenticate `gh` for `RomanAlexandroff/Love_Lamp`. Commit and push a clean
`main` branch after increasing `firmware_version` above the manifest version.
Run `make release` and confirm the summary. It builds the XIAO sketch and
publishes the firmware and its SHA-256 metadata to this repository's releases.
It does not inspect Wi-Fi credentials. Existing release tags are not replaced.

The release workflow downloads and verifies the asset against its metadata,
then opens a manifest pull request for review. GitHub Actions must be allowed
to create pull requests in the repository settings. The workflow preserves
`enabled`, so explicitly enable the intended entry in the reviewed PR when
ready. If Actions cannot open a PR, run `make publish-manifest` locally using
the release metadata and firmware in `build/firmware-release`, then review,
enable, commit, and push the manifest yourself. Publishing a release alone
does not enable updates.

Before delivery, test an OTA update and a deliberately unhealthy test image on
the actual XIAO board. Confirm the previous slot is selected automatically
after a failed startup. A desktop build cannot verify bootloader rollback or
electrical safety.

## Reuse notes

The checked-out `42-Smart-Cluster-Sign` sources and its
`08-cloud-pull-ota-updates.adoc` and `10-firmware-rollback.adoc` documents were
reviewed before implementation. Reuse/adaptation map:

| Prior project component | Lamp adaptation |
| --- | --- |
| `42-Smart-Cluster-Sign/src/ota.cpp` | `src/ota.cpp`: manifest selection, version check, partition-space check, streamed size/SHA-256 validation, and `Update` installation. TLS now validates against the ESP32 built-in CA bundle. |
| `src/ota_rollback.cpp` | `src/firmware_health.cpp`: ESP-IDF pending-verification and mark-valid/rollback calls. The source project currently uses ESP OTA state APIs; the older documentation describes a different manual-flag approach. |
| `src/telegram_bot.cpp` | `src/telegram.cpp`: chat filtering, update offsets, queued replies, and worker-task networking. |
| `src/utils.cpp` | `src/wifi.cpp`: station association management, persisted association-failure count, and provisioning portal. |
| `src/file_system.cpp` | `src/settings.cpp`: lamp-specific NVS configuration and runtime-state persistence, instead of sign-specific filesystem settings. |
| `src/battery_management.cpp` | `src/battery.cpp`: five averaged ADC1 samples, adapted to the ESP32-S3 oneshot driver and a separate ADC channel. The raw threshold must be calibrated for the sensing circuit. |
| `src/watchdog.cpp` | Not copied: board/core watchdog behavior still requires on-device validation. Network work is isolated from the main loop, but no project-specific watchdog policy is enabled yet. |

The sign's GPIOs, ADC scale, device settings, UI, credentials, and
`setInsecure()` transport were not carried over. The two projects remain
independent; OTA URLs point only to this lamp repository.

Useful hardware references:

- [Seeed XIAO ESP32-S3 getting started and pin map](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/)
- [ESP-IDF OTA and rollback behavior](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)

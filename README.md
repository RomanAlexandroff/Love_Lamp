# Love Lamp firmware

Arduino firmware for the Seeed XIAO ESP32-S3 lamp. It combines two-channel
lighting, touch gestures, a repeating incoming-message animation, Telegram,
Wi-Fi setup, and GitHub-hosted OTA updates.

## Project layout

- [`src/`](src) contains all firmware source files; it intentionally has no
  source subdirectories.
- [`ota/manifest.json`](ota/manifest.json) is this repository's public OTA
  manifest, updated automatically by `make release`.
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
The touch threshold and default 900 ms long-touch threshold require
measurement on the assembled lamp.

For a standalone XIAO test, connect a touch electrode to D4. Touch gestures
are reported on Serial; short touches also report the selected lamp mode.
D0 and D1 drive the lamp channels, not the XIAO's onboard LED.
The first successful startup measures and saves the untouched touch baseline.
Leave the touch surface untouched during this initial calibration. Later boots
reuse that baseline; it is not automatically recalibrated.
For touch troubleshooting, `touch_debug_logging` in `src/config.h` enables
touch readings, the current baseline and threshold, and the detected state
every 250 ms while awake. Start the lamp without touching the electrode, then record
several seconds of readings untouched, during a five-second hold, and after
release. These logs are not continuous during deep sleep. Touch wake is
configured through the Arduino touch-sensor API for the ESP32-S3 deep-sleep
controller. Each sleep attempt logs its requested threshold. A touch wake with
an inactive reading logs the reading, baseline, and threshold. An awake touch
activation logs its reading and delta from the saved baseline. The Arduino
touch readings are smoothed, not raw sensor samples.

The firmware does not measure battery voltage. A 4.2 V battery must not be
connected directly to a GPIO. The XIAO's onboard charger must not be used in
parallel with the lamp's existing charger.

When the lamp is off and the communication animation is inactive, the firmware
waits for network work to finish, then sleeps with touch and timer wake enabled.
At 100% brightness, normal lamp modes also use deep sleep, holding the LED
outputs at their on/off levels. At lower brightness they use light sleep with
PWM kept running. The timer schedules the next Telegram check approximately
10 minutes after the last attempt. If a check is overdue but the network is
unavailable, the next sleep timer is also 10 minutes; a touch can wake the lamp
sooner. The firmware remains awake during an illuminated animation phase, touch
gesture, feedback, or the setup portal.

The firmware uses 160 MHz for networking and requests 10 MHz after Wi-Fi has
stopped. The CPU does not run while asleep. Three independent switches in
`src/config.h` control manual frequency switching, lit-mode deep sleep and
lit-mode light sleep; all are enabled by default. These optimizations require
hardware testing, including touch reliability, LED output during transitions,
Wi-Fi and OTA, and battery-side current measurements. If needed, disable an
individual switch and rebuild.

During an animation's dark phase, the lamp sleeps until the next light phase or
a touch, after safely finishing active work. The cycle's elapsed time and any
deferred OTA request survive deep sleep in RTC memory. Telegram is not polled
while the animation is dark; commands and messages wait for a later poll.
After a dark-phase wake, Wi-Fi remains off until a poll or queued work is due,
or the animation is cancelled. Lamp mode, animation state, configuration and
touch baseline are retained in NVS.

Touch wake reuses the saved untouched baseline. A touch wake that has already
been released is treated as a short touch in every sleep mode; a false wake
could therefore cancel an animation or change the lamp mode. A detected
deep-sleep wake touch's duration includes Arduino startup time, but not the entire
ROM/bootloader wake time. Wake gestures are sampled before network work resumes,
until release or the five-second provisioning threshold. If touch sampling is
delayed, gesture classification uses the verified hold duration instead of
assuming the touch continued throughout the gap. A hold near a threshold, or
one interrupted by a long sampling delay, may therefore be classified as a
shorter gesture. Wake sensitivity and possible startup flashes must be tested
on the assembled device.

## First-time setup

Hold the touch surface for at least five seconds in any lamp mode to open
the **White Love Lamp** Wi-Fi network. Two fast cold-light flashes confirm
that it started. Connect without a password; only one device can connect at
a time. If the setup page does not open automatically, visit `http://192.168.4.1/`.
The portal accepts Wi-Fi credentials, a dedicated Telegram bot token, and the
permitted chat ID. The page is in Czech, has a light, responsive layout, and
shows only the Wi-Fi name and password and the brightness slider by default;
all other settings are under **Pokročilé nastavení** (Advanced settings).
The **Uživatelská příručka** link opens the Czech user manual on a separate
page, with a link back to the settings.
Select **Uložit a ukončit** (Save and exit) or **Zrušit** (Cancel) to close it. It also
closes if no device connects within two minutes, or when the connected device
disconnects. Provisioning never starts automatically.

The brightness slider and credential fields share one save button. The
brightness defaults to 100% and scales all lamp modes, communication
animations, and feedback. At 0%, even feedback flashes are dark. Enter only
the credentials to change; blank fields retain their saved values. A saved
Wi-Fi password cannot be cleared by leaving the field blank.

The red **Reboot** button at the bottom of Advanced settings closes the setup
portal and restarts the ESP32-S3. Unsaved settings are discarded.

Under **Pokročilé nastavení**, select one of 12 light animations. **Přehrát**
(Play) previews it until **Zastavit** (Stop), another preview, **Použít**
(Apply), or leaving provisioning. **Použít** immediately saves the selection
for incoming messages; the main save button does not save the selected
animation. Preview uses the saved brightness, so it is dark at 0%. A preview
temporarily overrides a running message animation without cancelling its
cycle; the cycle resumes at its current phase when the preview stops.
**Ohňostroj!** is a five-second repeating sequence of quick warm and cold
flashes with fading sparks.
Selections of retained animations from earlier firmware are preserved.
If an earlier selection was removed, the original heartbeat is used instead.

The touch sensitivity slider ranges from 50% to 150%, with the original 6%
baseline threshold (minimum 40 raw counts) at 100%. Higher sensitivity lowers
the threshold. **Apply** temporarily tests a setting while the portal remains
open; **Obnovit výchozí** (Restore default) moves the slider to 100%.
**Uložit a ukončit** persists
the slider and the long-touch duration (100-4999 ms). Cancel, disconnect, or
timeout discards an unsaved sensitivity test. A fixed calibration does not
guarantee identical behavior when grounding, charging, or surroundings change;
test both normal touch and deep-sleep wake in those conditions.

The setup network is open and unencrypted. Anyone nearby can connect first and
access the portal or observe credentials entered there; use it in a trusted
place and do not add real credentials to the repository.

After provisioning, a Telegram `message` from the configured chat starts the
light cycle. A short touch cancels it; a long touch cancels it and attempts to
send a randomly selected Czech affectionate reply. A short touch also queues
"Ivanka si všimla tvého projevu" for the configured Telegram chat.
If offline, the confirmation is retained and retried when connectivity returns.
The first illuminated phase lasts three minutes, followed by two minutes of
darkness. Subsequent phases repeat one minute of light and two minutes of
darkness. During each illuminated phase, the selected animation plays. The
default is the original double heartbeat with randomized warm/cold
transitions. The cycle ends after 12 hours or a short or long touch.

A long touch released before five seconds retains the reply behavior; a
five-second hold opens provisioning without sending a reply or changing the
lamp mode. A long touch produces two warm brightness pulses immediately as
confirmation of the gesture, regardless of message delivery. Send failures
are logged and queued messages are retried; they do not produce light feedback.
The preceding lamp mode resumes after feedback. These animations use 5 kHz PWM
on the warm and cold GPIOs;
all output is scaled by the saved brightness. PWM and touch behavior must be
checked on the actual lamp.

When a Telegram poll detects `/demo`, the lamp confirms it in the chat before
starting the selected animation continuously. The confirmation is best-effort:
a send failure is logged and the demo still starts. The usual message-cycle
dark phases and 12-hour limit do not apply, but darkness built into an
animation still does, as does saved brightness. The lamp closes setup, stops
Wi-Fi and clock synchronization,
and suspends Telegram and OTA work before the demo starts. An in-progress OTA
download is interrupted and deferred; if an update has already entered its
final commit, it may finish and reboot before the command can be processed.
Pending messages and update requests remain queued. Touching the sensor stops
the demo and restores the previous lamp mode without sending a touch reply or
opening setup; networking then resumes. The demo also ends on any reset.

While running the demo, the CPU uses the configured idle frequency and the
network worker is suspended. The CPU stays awake to update the animation and
sample touch; light sleep is not enabled for this dynamic mode without hardware
validation. Battery life, touch responsiveness, and animation smoothness must
be measured on the lamp. The existing brownout protection still applies.
Polling can take up to 10 minutes, and Telegram is not polled during a normal
message animation's dark phases.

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
`/reboot` saves the Telegram update offset (so the command is not replayed),
replies "Rebooting.", and restarts the ESP32-S3 through `ESP.restart()`, a full
software reset that boots the firmware from the start.
`/status` replies in the configured chat with the firmware version, UTC system
time, connected Wi-Fi SSID and signal strength in dBm, light state, and saved
brightness percentage. Other unrecognized commands are ignored.
The active-cycle flag and synchronized start time are stored in NVS so the
12-hour limit and current animation phase can be restored after a reboot. If
the clock cannot be synchronized after a reboot, the cycle runs from the boot
time until NTP becomes available; exact elapsed time across a fully powered-off
interval cannot be known without an external clock source.

## OTA and rollback

OTA checks the repository manifest and requires an HTTPS URL, exact image size,
SHA-256 match, and sufficient inactive-slot space before installation. The
manifest is written only by `make release`, so its version, URL, byte size, and
SHA-256 digest always describe the same published image. Use a monotonically
increasing `major.minor.patch` version in [`src/config.h`](src/config.h). The bootloader marks
the new app pending verification; local configuration, touch, and LED startup
must pass before the firmware calls `esp_ota_mark_app_valid_cancel_rollback()`.
Wi-Fi and Telegram availability are intentionally not part of this health
decision.
The sketch overrides Arduino Core's weak `verifyRollbackLater()` hook so the
core does not auto-confirm the image before these local checks run.

### Firmware Release Manager

Install `git`, `gh`, Python 3, Arduino CLI and the build dependencies above;
authenticate `gh` for `RomanAlexandroff/Love_Lamp`. To release:

1. Increase `firmware_version` in [`src/config.h`](src/config.h) above the
   manifest version.
2. Run `make release` on `main` and confirm the summary.
3. Send `/ota` to the lamp.

`make release` builds the XIAO sketch, commits your `src/` changes as
`Release vX.Y.Z`, pushes them, publishes the GitHub release with the firmware
and its SHA-256 metadata, then verifies the asset, updates and enables the
manifest, and commits and pushes it. It refuses to run with changes outside
`src/`, off `main`, behind `origin/main`, or if the tag already exists. It does
not inspect Wi-Fi credentials, and existing release tags are not replaced.
`make publish-manifest` remains only for manual recovery from
`build/firmware-release`.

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
| `src/watchdog.cpp` | Not copied: board/core watchdog behavior still requires on-device validation. Network work is isolated from the main loop, but no project-specific watchdog policy is enabled yet. |

The sign's GPIOs, ADC scale, device settings, UI, credentials, and
`setInsecure()` transport were not carried over. The two projects remain
independent; OTA URLs point only to this lamp repository.

Useful hardware references:

- [Seeed XIAO ESP32-S3 getting started and pin map](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/)
- [ESP-IDF OTA and rollback behavior](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)

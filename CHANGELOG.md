# Changelog

Published versions use immutable Git tags and GitHub Releases. This file records
component changes; ESPHome itself has a separate version.

## [Unreleased]

### Added

- Optional `climate_temperature_source` to choose supply-air (T2) or return-air
  temperature (T3) for the climate entity (#108). Supply air is the default.
- T1 to T4 temperature sensors send the mean of one minute's readings once a
  minute by default (`throttle_average: 60s`; 0.1 °C steps instead of 0.5 °C
  flicker); `filters:` in the YAML replaces it.
  The climate's current temperature follows the smoothed sensor value.
- Optional `climate_absent_fan_mode` to show Absent as a named custom fan mode
  instead of Quiet, and `climate_off_mode` for a climate mode Off that sets both
  absent percentages to 0 % and restores them when the fans should run again.
- ComfoSense panel settings as entities (see `doc/comfosense.md`):
  - Writable time delays (command 0xCB): bathroom switch on/off delay, L1
    switch-off delay, boost ventilation time, filter warning interval, RF high
    times and kitchen hood switch-off delay, limited to the installer ranges.
  - `comfort_temperature_number`, a number entity for the comfort temperature.
  - Writable installer options (command 0xD7): preheating, bypass, fireplace,
    kitchen hood, post-heating and its PWM mode as switches; unit type,
    enthalpy exchanger and EWT as selects. They are disabled by default and
    never restored by the ESP.
  - `priority_select` (P58, command 0x9F): analog inputs or weekly program.
  - Fault history (`last_error`, `second_last_error`, `third_last_error`, P71..P73).
  - Version text sensors: bootloader, firmware, connector board and CC-Ease.
  - `self_test` and `settings_reset` buttons (command 0xDB, P76 and P75).
  - Switching input binary sensors (command 0x03): step switches L1/L2,
    bathroom switches, kitchen hood switch, external filter, heat recovery.
- `heat_recovery_efficiency` (exhaust side) and `supply_air_efficiency`
  sensors. They are unknown while the bypass is open, frost protection runs,
  or indoor and outdoor differ by less than
  `efficiency_min_temperature_difference` (default 5 K).
- Version text sensors collapse the padding of the name field and drop the
  lone "v" the connector board sends ("CBC v0.06").
- Public methods `set_fan_level()`, `set_time_delay()`, `start_self_test()` and
  `reset_settings()` for lambdas.

### Changed

- Fan level numbers accept the installer range of each level: absent 0 or
  15..97, low 16..98, medium 17..99, high 18..100 (previously 15..95 for all).
  Each level must stay above the level below it. Default UI limits follow.
  Rejected changes now return the number to the device value.
- Discarded replies (wrong length or checksum) are logged at debug level
  instead of as warnings. On a line shared with the ComfoSense panel, a stray
  0x00 byte now and then spoils a reply; the next poll brings the value again,
  so the warnings only filled the Home Assistant log.

### Fixed

Commands got lost when a ComfoSense shared the line without `proxy_uart`
(measured on a ComfoAir 160: up to 13 s per change, sometimes not taken at
all; now about 2 s, with no lost frame in a full test run):

- The ESP sends only in the pause after a reply to the panel, which polls the
  unit every 200 ms, one frame per pause. Before, the ESP's 2 second cycle met
  the panel's cycle at the same point each time, so a command that collided
  collided again on every resend. A panel silent for a second counts as absent.
- Control commands wait 500 ms after a control command and for the reply to a
  running poll.
- A level command waits until the unit reports the new fan levels: the unit
  dropped new fan levels when a level command followed them, for example when
  switching the climate entity Off.
- A level and fan levels are checked against the unit's next reply, not before
  1.5 seconds, and sent again at most three times. A resend that waited in the
  queue keeps its retry count.
- While a write waits for its check, the level is asked for at each update,
  also after an unanswered reply or one that came too early to be checked.

### Diagnostics

- Verbose logs show each frame sent with its data and each frame received;
  debug logs show polls the unit did not answer.
- Replies the component does not decode (often ones the ComfoSense asked for)
  are logged with their data when it changes.
- A reply with the wrong length is logged with its raw frame.

## [1.1.0]

### Added

- Automatic releases on master when VERSION changes, gated on metadata validation
  and the existing CI/firmware builds. Release PRs record hardware evidence and limits.

### Fixed

- The climate entity no longer reports mode Off, which it did not advertise as
  supported. The mode is always Fan only, including before the first readback.
- Absent is now the Quiet fan mode instead of Off: the fans keep running at the
  absent percentages. Commands that still send fan mode Off select Absent.
- `filter_warning_weeks` uses Home Assistant's week unit `w` instead of `weeks`.
- The climate target temperature is unknown until the unit reports it. It was
  uninitialised memory (usually 0°C) in the first publication after boot.
- A comfort temperature is rounded to the nearest 0.5°C step before sending
  instead of being truncated (21.49 now sends 21.5, not 21.0).
- Unit versions are logged when they arrive. At boot the configuration dump ran
  before the replies and printed zeros.

### Changed

- The climate `name` uses ESPHome's standard entity-name validation and is no
  longer required. `name: None` now uses the device's friendly name instead of
  creating an entity called "None"; names containing `/` get ESPHome's warning.
  Existing names register the same entity, so Home Assistant entity IDs stay.
- Removed the unused `set_name()` overrides and `name` member.
- The unit-size select implements ESPHome's preferred index-based `control()`
  instead of the string overload, avoiding a string lookup per change.
- Entities have default icons, and HA device classes where one fits: `duration`
  for the hour and minute values and `response_age`; `opening` for
  `bypass_valve_open`; `problem` for `filter_status_full`; `running` for
  `supply_fan_active`; `cold` for `frost_protection_active`; `heat` for
  `preheating_state` and `preheating_active`. Icons, device classes and
  categories set in YAML still take precedence.
- Operating-hour counters use state class `total_increasing` instead of
  `measurement`, because they only count up.
- `frost_protection_minutes` and `filter_warning_weeks` are diagnostic entities.

### User actions

- Automations and dashboards that check or set climate fan mode `off` or HVAC
  mode `off` for Absent must use fan mode `quiet` and HVAC mode `fan_only`.
- After the `filter_warning_weeks` unit change, Home Assistant pauses that
  sensor's long-term statistics and raises a Repairs issue. Choose to update the
  unit of the historic values to keep the history (1 `weeks` = 1 `w`).
- Binary sensors with a new device class show HA's matching state names, for
  example Open/Closed for `bypass_valve_open` and Problem/OK for
  `filter_status_full`. Automations compare the unchanged `on`/`off` states.
- The operating-hour counters' long-term statistics are kept as running totals
  from the update on; earlier statistics keep their min/max/mean values.
- `frost_protection_minutes` and `filter_warning_weeks` move to the device's
  Diagnostic section in Home Assistant.

## [1.0.0]

First tagged release, prepared from the existing component and its review fixes.
It is not published until the release workflow succeeds on merged `master`.

### Fixed

- Escaped payloads containing marker bytes and command-specific short responses.
- Proxy ownership across an intermediate ACK and its matching read response.
- Climate current temperature without an optional temperature sensor.
- Preservation of device fan calibration when only one tuning number is exposed.
- Installer writes before device settings arrive or after communication is lost.
- Displayed controls now use device-confirmed values with prompt readback.
- Polling when only motor-current sensors are configured.
- Fan/bypass units and device classes, including the previously merged PR #100.
- Motor-current values are identified as raw ADC counts, not amperes.
- An absent enthalpy temperature sensor reports unavailable instead of -20°C.
  Presence value 2 (exchanger without sensor) is also handled.

### Added

- Optional serial `connected` and `response_age` diagnostics, a 90-second default
  communication timeout, and invalidation of numeric readings on timeout.
- Regression coverage for escaped markers, every short decoder payload,
  ACK/reply timing, confirmed controls, partial tuning configurations and timeout
  recovery. The native CI harness runs with address/undefined-behavior sanitizers.
- Local-source validation of public examples, a scheduled latest-stable ESPHome
  check, dependency/build caches, and a manual release workflow gated on CI.
- Authenticated examples using secrets, pinned component sources, contribution
  and issue templates, and a documented hardware smoke-test/release procedure.

### User actions

Development tooling: Pylint is pinned to 4.0.9, which fixes the stats-cache pickle
deserialization advisory reported by Dependabot. Reinstall `requirements-dev.txt`
when linting locally; this dependency is not included in device firmware.

- Move installation sources to `ref: v1.0.0` after publication; use `refresh: never`
  for immutable tags. Updating source does not flash a device automatically.
- Replace placeholders in `secrets.example.yaml` with unique credentials. Web
  examples now require authentication; native API examples require encryption.
- Omit obsolete fan-number `initial_value`: settings come from the device.
  Exposed tuning numbers and the installer-size select are disabled by default
  in Home Assistant. Enable them deliberately when needed.
- Fan levels formerly labelled m³ now use %. Home Assistant may require updating
  or deleting their old long-term statistics. Raw motor-current sensors also
  lose the A unit; review their statistics and any automations using that unit.
- Climate Off means Absent, whose fans can still run. Gate binary/text-based
  automations on serial `connected`; those entities retain their last values
  during a communication outage.

### Compatibility evidence

Baseline CI targets ESPHome 2026.8.1 and 2026.10.0 on ESP32-S3/ESP-IDF,
ESP32/ESP-IDF, ESP32/Arduino and ESP8266. The native host harness targets
2026.10.0. Builds and synthetic fixtures do not establish physical timing or
model-specific behavior; hardware evidence must be recorded before publication.

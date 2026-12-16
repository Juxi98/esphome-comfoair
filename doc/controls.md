# Controls and communication health

The climate entity displays values reported by the ventilation unit. Changing a
fan mode or comfort temperature sends a command and schedules a readback on the
next available two-second poll slot. Rejected, expired, or ignored commands do
not change the displayed device state. Filter/error resets are not retried
automatically.

The climate entity's current temperature is the supply-air temperature (T2, air
entering the house) by default. Set `climate_temperature_source: return_air`
under `comfoair` to display return-air temperature (T3, air extracted from the
house) instead. Neither option requires the corresponding standalone sensor.
When that sensor is configured, the climate shows its filtered value, so both
show the same smoothed temperature; without it, the raw reading. If the unit marks
the selected reading as absent, the current temperature is unknown; it does not
fall back to the other reading. The target remains the unit's comfort setpoint
for bypass and heat recovery, not a supply-air heating setpoint.

The unit reports temperatures in 0.5 °C steps. The T1 to T4 sensors
(`outside_air_temperature`, `supply_air_temperature`, `return_air_temperature`,
`exhaust_air_temperature`) therefore send the mean of all readings of one
minute, once a minute, by default (`throttle_average: 60s`): values move in
0.1 °C steps instead of flickering between two half degrees. The mean is by
time, not by count, because readings come every few seconds when a ComfoSense
panel shares the line (the ESP decodes the panel's replies too) and every
update cycle without one. Until the first minute has passed, the climate shows
the raw reading. Any
`filters:` entry on such a sensor replaces this default; `filters: []` turns
smoothing off.

Climate fan **Quiet** means the unit's **Absent** ventilation level. Fans may
continue running at the configured absent percentages, so the climate mode stays
**Fan only**. Fan mode **Off**, used for Absent up to version 1.0.0, is still
accepted as Absent but is no longer offered or reported.

Two options under `comfoair` change this:

```yaml
comfoair:
  climate_absent_fan_mode: "Abwesend" # Absent as a fan mode with this name, instead of Quiet
  climate_off_mode: true # also offer climate mode Off
  climate_auto_fan_mode: false # leave out fan mode Auto (default: offered)
```

Fan mode **Auto** sends level 0. A ComfoAir 160 without sensors at its analog
inputs (firmware 1.40) answers with Absent: it reports level 1 and shows "A" in
its display data. The AUTO/MAN key of a ComfoSense works inside the panel and
does not reach the unit. Leave Auto out on such a unit.

With `climate_off_mode`, mode **Off** writes 0 % to both absent percentages and
selects Absent, so both fans stop. Off is reported while the unit is at Absent
with both absent percentages at 0 %. Choosing **Fan only** or any fan mode gives
the absent percentages their last nonzero values back (15 % if none was seen since
the ESP started). The absent percentage must stay below Low, or the write is
rejected. A ComfoSense in automatic mode still changes the level at its next
switching time.

## Installer settings

Fan-percentage numbers and the unit-size select belong to the configuration
category and are disabled by default in Home Assistant. Enable them only when
needed. Examples omit the unit-size control entirely.

Changing one fan percentage preserves the seven other values read from the
device, including values whose number entities are not configured. Writes are
blocked until a complete valid ventilation response arrives. Each level accepts
the integer range of the installer manual (P30..P37), the same values the
ComfoSense panel allows:

| Level | Range | Default UI limits |
| --- | --- | --- |
| Absent | 0, or 15..97 (0 stops that fan) | 0..97 |
| Low | 16..98 | 16..98 |
| Medium | 17..99 | 17..99 |
| High | 18..100 | 18..100 |

Every level must also stay above the level below it on the same fan (an absent
level of 0 puts no bound on low). A rejected value is logged and the number
returns to the device value. Optional UI min/max limits must stay inside the
level's range. `initial_value` is deliberately unsupported: firmware must not
replace installer calibration with YAML defaults. The sync button resends the
cached settings; normal number changes already send their change.

Unit-size writes similarly require a status response. Both fan tuning and unit
size are shown as changed only after a device response confirms them. Queued
commands expire after five seconds and log a warning; the component then reads
the actual settings. Do not use these controls as part of routine automations.

Without `proxy_uart`, a ComfoSense on the unit's controller connector shares
the line with the ESP and polls the unit every 200 ms. The component sends
only in the pause after a reply to the panel (10 to 90 ms after it, one frame
per pause); polls and control commands wait for the next pause. A panel that
stays silent for a second counts as absent, and the ESP then sends at once.
Before this, the ESP's 2 second poll cycle met the panel's cycle at the same
point each time, so a lost command was lost again on every resend.

Without `proxy_uart`, the component pauses 500 ms after each control command
before it sends the next command or poll; commands in between wait in the same
queue. A control command also waits for the reply to a poll that is still
running. The unit dropped new fan levels when a level command followed them
within 500 ms, so a level command waits until the unit reports the new fan
levels (or they are given up). A level chosen in the climate entity, and fan
levels written with 0xCF, are checked against the next level reply and sent
again, at most three times, if the unit still reports other values within 15
seconds. Replies in the first 1.5 seconds after a write are not checked,
because the unit can still show the old values. While a write waits for its
check, the level is asked for again at each update (every 2 seconds), also
when an earlier reply came too soon to be checked. Without such a check, a
readback that gets no reply is asked again at most three times. Auto is not
checked, because the
unit then reports the level the panel chose.

All other writable settings follow the same rules: they are written as the
complete block the unit expects, built from the unit's last reply, and only
after that reply arrived. The component reads the block back right after a
write. See [ComfoSense mapping](comfosense.md) for the full list.

A wall controller connected to the unit's own controller connector (not through
`proxy_uart`) can change a setting between the ESP's last read and its write.
The ESP then writes back the older value of the other settings in that block.
Change installer settings in one place at a time.

## Communication status

Optional diagnostics under `comfoair`:

```yaml
connected:
  name: Ventilation communication
response_age:
  name: Ventilation response age
communication_timeout: 90s
```

Only a supported response with a valid frame and sufficient payload refreshes
communication health. Bytes, ACKs, unknown messages, and short responses do not.
Health is checked once per second. The default timeout allows several regular
poll cycles; allow additional time if a busy wall controller delays ESP polls.

On timeout the component raises a warning, reports `connected: false`, publishes
unknown (`NaN`) for numeric measurements and climate temperatures, and blocks
installer writes until their device baselines are received again. Binary/text
entities retain their last reported values: gate automations using them on
`connected`, particularly fault/filter/preheating automations. MQTT consumers
must treat non-finite numeric values as unavailable and also check connectivity.
ESP network availability alone does not establish ventilation-unit availability.

The two `motor_current_*` sensors are raw ADC counts, not amperes. Their entity
keys stay the same, but they have no current device class or physical unit.
No unverified ADC-to-current conversion is applied.

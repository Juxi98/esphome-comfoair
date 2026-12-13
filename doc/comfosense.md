# ComfoSense panel in Home Assistant

This page maps the menus of the ComfoSense wall panel (CS 67) and the
installer parameters of the ComfoAir 160 to entities of this component. The
panel may stay connected: the unit accepts commands from both.

## What the unit stores, what the panel stores

The unit stores the fan levels, time delays, comfort temperature, installer
options, fault history and operating hours. The component reads and writes
these over RS232.

The panel itself stores its weekly programs (PROG), its clock (CLOCK), the
party timer and the cooker hood timer. The serial protocol has no command for
them, so they cannot be read or written. Build them in Home Assistant instead,
for example with a schedule helper and an automation that sets the climate fan
mode. If the panel keeps running its own program, it overrides the level that
Home Assistant set at its next switching time; switch the panel's program off
when Home Assistant takes over.

The protocol also has no known command for the panel's FAN menu (supply or
exhaust fan off). To stop one fan, set its absent level to 0 % and select
Absent.

## Panel and ESP on the same line

Without `proxy_uart` the panel stays on the unit's KFB terminals and the ESP on
the RS232 service socket. Both reach the same serial port of the unit:

- The panel polls the unit every 200 ms in a fixed order (requests for
  temperatures, faults, inputs, display data and others). The ESP receives all
  of the unit's replies and uses the pause after each one to send (see
  [controls](controls.md)).
- The unit's reply 0x3C carries the panel's display segments (layout as for
  command 0x39 in `registers.h`): byte 5 is the level digit (A, 1, 2, 3), and
  byte 1 shows the MANUAL symbol (0x10).
- When the level is changed through the ESP, the ComfoSense 67 switches to
  AUTO with a temporary manual level (blinking arrow at MAN). The panel does
  this on its own: the unit's display data keeps showing MANUAL, and the same
  happens with a plain RS232 command and without weekly program entries. A
  level set at the panel itself stays in permanent manual mode.

## Mapping

| Panel / parameter | Meaning | Entity key | Type |
| --- | --- | --- | --- |
| Level buttons, AUTO | Ventilation level | climate fan mode | climate |
| COMF, P41 | Comfort temperature 12..28 °C | climate target, `comfort_temperature_number` | climate, number |
| P30..P33 | Exhaust air absent / low / medium / high | `return_air_level_absent` .. `_high` | number |
| P34..P37 | Supply air absent / low / medium / high | `supply_air_level_absent` .. `_high` | number |
| P20 | Kitchen hood switch-off delay 0..120 min | `extractor_hood_switch_off_delay` | number |
| P21 | Bathroom switch on delay 0..15 min | `bathroom_switch_on_delay` | number |
| P22 | Bathroom switch off delay 0..120 min | `bathroom_switch_off_delay` | number |
| P23 | L1 switch-off delay 0..120 min | `l1_switch_off_delay` | number |
| P24 | Filter warning 10..26 weeks | `filter_warning_interval` | number |
| P25 | RF high time short 1..20 min | `rf_high_time_short` | number |
| P26 | RF high time long 1..120 min | `rf_high_time_long` | number |
| P27 | Boost ventilation 0..120 min | `boost_ventilation_time` | number |
| P50 | Fireplace present | `fireplace_installed` | switch |
| P51 | Frost protection (preheater) present | `preheating_installed` | switch |
| P52 | Frost protection mode | `frost_protection_level` | text sensor (read only) |
| P56 | Unit size | `size_select` | select |
| P58 | Priority: analog inputs or weekly program | `priority_select` | select |
| P59 | Enthalpy exchanger | `enthalpy_select` | select |
| | Bypass present | `bypass_installed` | switch |
| | Kitchen hood, post-heating, PWM | `kitchen_hood_installed`, `postheating_installed`, `postheating_pwm_mode` | switch |
| | Unit type left / right | `type_select` | select |
| | EWT (ground heat exchanger) | `ewt_select` | select |
| P70 | Software versions | `firmware_version`, `bootloader_version`, `connector_board_version`, `cc_ease_version` | text sensor |
| P71..P73 | Last three faults | `last_error`, `second_last_error`, `third_last_error` | text sensor |
| P74 | Reset faults | `error_reset` | button |
| P75 | Reset all settings | `settings_reset` | button |
| P76 | Self-test | `self_test` | button |
| P77 | Reset filter hours | `filter_reset` | button |
| STATE | Temperatures, fan speeds, bypass, hours | existing sensors | sensor |
| | Switching inputs | `bathroom_switch_input`, `kitchen_hood_switch_input`, `external_filter_input`, ... | binary sensor |

Fault codes use the panel's names: A1..A4 temperature sensors T1..T4, A5
bypass motor, A6 frost protection motor, A7 and A8 preheater, E1 exhaust fan,
E2 supply fan, EA1 and EA2 enthalpy exchanger.

## Heat recovery efficiency

`heat_recovery_efficiency` is calculated on the exhaust side:

    (T3 return - T4 exhaust) / (T3 return - T1 outside)

This is the better measure for units without a separate airflow measurement:
the supply fan warms the supply air, and the supply sensor sits behind it.
`supply_air_efficiency` gives the supply side,
`(T2 supply - T1 outside) / (T3 return - T1 outside)`, for comparison.

Both are unknown while the bypass is open, while frost protection runs, and
while return and outside air differ by less than
`efficiency_min_temperature_difference` (default 5 K), because small
differences make the ratio meaningless. Values are limited to 0..100 %.

A value is calculated for every temperature reply. The ESP also sees the unit's
replies to a connected panel, so with a panel this can be every one or two
seconds. Use a time-based filter: `throttle_average` ignores unknown values
and sends one value per period.

## Example

```yaml
comfoair:
  id: comfoair_unit
  name: Ventilation
  uart_id: uart_bus
  efficiency_min_temperature_difference: 5
  heat_recovery_efficiency:
    name: Heat recovery efficiency
    filters:
      # One-minute mean, then a five-minute moving mean every minute.
      - throttle_average: 60s
      - sliding_window_moving_average:
          window_size: 5
          send_every: 1
  supply_air_efficiency:
    name: Supply air efficiency
    filters:
      - throttle_average: 60s
  comfort_temperature_number:
    name: Comfort temperature
    disabled_by_default: false
  return_air_level_absent:
    name: Exhaust air absent
    disabled_by_default: false
  supply_air_level_absent:
    name: Supply air absent
    disabled_by_default: false
  bathroom_switch_on_delay:
    name: Bathroom switch on delay
  bathroom_switch_off_delay:
    name: Bathroom switch off delay
  boost_ventilation_time:
    name: Boost ventilation time
  filter_warning_interval:
    name: Filter warning interval
  extractor_hood_switch_off_delay:
    name: Kitchen hood switch-off delay
  firmware_version:
    name: Firmware version
  last_error:
    name: Last fault
  second_last_error:
    name: Second last fault
  third_last_error:
    name: Third last fault
  self_test:
    name: Self-test
  preheating_installed:
    name: Preheater installed
  bypass_installed:
    name: Bypass installed
  fireplace_installed:
    name: Fireplace
  enthalpy_select:
    name: Enthalpy exchanger
  priority_select:
    name: Priority
```

Installer switches, selects, setting numbers and the self-test and settings
reset buttons are disabled by default in Home Assistant. A wrong installer
option can switch off parts of the unit (for example frost protection).

#pragma once

#include "esphome/components/comfoair/comfoair.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <vector>

// Keep checks active even when the firmware build defines NDEBUG.
#define CHECK(condition)                                                                                               \
  do                                                                                                                   \
  {                                                                                                                    \
    if (!(condition))                                                                                                  \
    {                                                                                                                  \
      std::fprintf(stderr, "Protocol check failed at line %d: %s\n", __LINE__, #condition);                            \
      std::abort();                                                                                                    \
    }                                                                                                                  \
  } while (0)

class TestUART : public esphome::uart::UARTComponent
{
public:
  std::vector<uint8_t> output;
  std::deque<uint8_t> input;
  void write_array(const uint8_t *data, size_t len) override { output.insert(output.end(), data, data + len); }
  bool peek_byte(uint8_t *data) override
  {
    if (input.empty())
      return false;
    *data = input.front();
    return true;
  }
  bool read_array(uint8_t *data, size_t len) override
  {
    if (input.size() < len)
      return false;
    while (len--)
    {
      *data++ = input.front();
      input.pop_front();
    }
    return true;
  }
  size_t available() override { return input.size(); }
  esphome::uart::UARTFlushResult flush() override { return esphome::uart::UARTFlushResult::UART_FLUSH_RESULT_SUCCESS; }

protected:
  void check_logger_conflict() override {}
};

class TestComfoAir : public esphome::comfoair::ComfoAirComponent
{
public:
  using ComfoAirComponent::bootloader_version_;
  using ComfoAirComponent::bootloader_version_received_;
  using ComfoAirComponent::bus_busy_since_;
  using ComfoAirComponent::bus_owner_;
  using ComfoAirComponent::BusOwner;
  using ComfoAirComponent::calcChecksum_;
  using ComfoAirComponent::caRxIdx_u8;
  using ComfoAirComponent::check_communication_;
  using ComfoAirComponent::checkRx_;
  using ComfoAirComponent::connector_board_version_;
  using ComfoAirComponent::connector_board_version_received_;
  using ComfoAirComponent::control_gap_ms_;
  using ComfoAirComponent::fan_levels_written_at_;
  using ComfoAirComponent::firmware_version_;
  using ComfoAirComponent::firmware_version_received_;
  using ComfoAirComponent::last_command_sent_;
  using ComfoAirComponent::last_display_frame_;
  using ComfoAirComponent::last_health_check_;
  using ComfoAirComponent::last_unit_rx_;
  using ComfoAirComponent::last_valid_response_;
  using ComfoAirComponent::level_polled_at_;
  using ComfoAirComponent::panel_reply_at_;
  using ComfoAirComponent::level_written_at_;
  using ComfoAirComponent::parseRxMessage_;
  using ComfoAirComponent::queued_command_count_;
  using ComfoAirComponent::queued_commands_;
  using ComfoAirComponent::send_control_command_;
  using ComfoAirComponent::temperatures_polled_at_;
  using ComfoAirComponent::update_counter_;
  using ComfoAirComponent::write_command_;
  // Most tests send commands back to back; the pause is tested on its own.
  TestComfoAir() { this->control_gap_ms_ = 0; }
};

// Display proxy: the unit is on uart, the ComfoSense display on display.
inline void run_proxy_tests()
{
  using namespace esphome;
  TestUART unit, display;
  TestComfoAir component;
  component.set_uart_parent(&unit);
  component.set_proxy_uart_component(&display);
  const std::vector<uint8_t> poll_level = {
      7, 0xF0, 0, CMD_GET_VENTILATION_LEVEL, 0, uint8_t(0xAD + CMD_GET_VENTILATION_LEVEL), 7, 0x0F};

  // A poll that cannot be sent keeps its slot. A slot without entities still
  // advances, also after an earlier failed send.
  component.caRxIdx_u8 = 3; // The unit is sending a frame.
  component.update_counter_ = 3;
  component.update();
  CHECK(unit.output.empty() && component.update_counter_ == 3 && !component.last_command_sent_);
  component.caRxIdx_u8 = 0;
  component.update_counter_ = 0; // Fan status, but no fan entities.
  component.update();
  CHECK(unit.output.empty() && component.update_counter_ == 1);
  component.update_counter_ = 3;
  component.update();
  CHECK(unit.output == poll_level && component.update_counter_ == 4);
  CHECK(component.bus_owner_ == TestComfoAir::BusOwner::ESP);

  auto set_level_frame = [](uint8_t level)
  {
    return std::vector<uint8_t>(
        {7, 0xF0, 0, CMD_SET_LEVEL, 1, level, uint8_t(0xAD + CMD_SET_LEVEL + 1 + level), 7, 0x0F});
  };
  auto receive = [&](TestUART &from, const std::vector<uint8_t> &bytes)
  {
    from.input.assign(bytes.begin(), bytes.end());
    component.loop();
  };

  // A truncated reply and the transaction timeout must not block the bus.
  receive(unit, {7, 0xF0, 0});
  CHECK(component.caRxIdx_u8 != 0);
  component.bus_busy_since_ = esphome::millis() - 600;
  component.loop();
  CHECK(component.bus_owner_ == TestComfoAir::BusOwner::IDLE && component.caRxIdx_u8 == 0);
  unit.output.clear();
  component.set_level(2);
  CHECK(unit.output == set_level_frame(2));
  receive(unit, {7, 0xF3});
  CHECK(component.bus_owner_ == TestComfoAir::BusOwner::IDLE && display.output.empty());

  // The same for a truncated frame while the bus is idle.
  receive(unit, {7, 0xF0, 0});
  CHECK(component.caRxIdx_u8 != 0);
  component.last_unit_rx_ = esphome::millis() - 600;
  component.loop();
  CHECK(component.caRxIdx_u8 == 0);
  unit.output.clear();
  component.set_level(3);
  CHECK(unit.output == set_level_frame(3));
  receive(unit, {7, 0xF3});

  // Wire frames with checksum and escaping, from a component without proxy.
  auto frame_of = [](uint8_t command, const std::vector<uint8_t> &payload)
  {
    TestUART out;
    TestComfoAir encoder;
    encoder.set_uart_parent(&out);
    encoder.write_command_(command, payload.data(), payload.size());
    return out.output;
  };
  const auto display_poll = frame_of(CMD_GET_VENTILATION_LEVEL, {});
  const auto unit_reply = frame_of(RES_GET_VENTILATION_LEVEL, {15, 35, 50, 15, 35, 50, 35, 35, 2, 1, 70, 70});
  // The display polls, the unit replies to the display, and the display ACKs.
  auto display_transaction = [&]()
  {
    unit.output.clear();
    display.output.clear();
    receive(display, display_poll);
    CHECK(unit.output == display_poll && component.bus_owner_ == TestComfoAir::BusOwner::PROXY);
    unit.output.clear();
    receive(unit, unit_reply);
    CHECK(unit.output.empty() && display.output == unit_reply); // The display ACKs, not the ESP.
    CHECK(component.bus_owner_ == TestComfoAir::BusOwner::IDLE);
    receive(display, {7, 0xF3});
    CHECK(unit.output == std::vector<uint8_t>({7, 0xF3}));
  };
  auto after_quiet_window = [&]()
  {
    component.last_display_frame_ = esphome::millis() - 300;
    unit.output.clear();
    component.loop();
    return unit.output;
  };

  // A climate request while the display owns the bus is queued, not dropped.
  receive(display, display_poll);
  CHECK(component.bus_owner_ == TestComfoAir::BusOwner::PROXY);
  unit.output.clear();
  auto high = component.make_call();
  high.set_fan_mode(climate::CLIMATE_FAN_HIGH);
  component.control(high);
  CHECK(unit.output.empty() && component.queued_command_count_ == 1);
  // The command waits for the unit's reply and the display's ACK. Polls wait
  // for queued commands.
  receive(unit, unit_reply);
  component.loop();
  component.update_counter_ = 3;
  component.update();
  CHECK(unit.output.empty() && component.update_counter_ == 3);
  // A display that polls again at once must not starve the queue: the ESP
  // command goes first, and the display poll waits for its ACK.
  display.output.clear();
  std::vector<uint8_t> ack_and_poll = {7, 0xF3};
  ack_and_poll.insert(ack_and_poll.end(), display_poll.begin(), display_poll.end());
  receive(display, ack_and_poll);
  std::vector<uint8_t> ack_and_level = {7, 0xF3};
  const auto level_high = set_level_frame(4);
  ack_and_level.insert(ack_and_level.end(), level_high.begin(), level_high.end());
  CHECK(unit.output == ack_and_level);
  CHECK(component.queued_command_count_ == 0 && component.bus_owner_ == TestComfoAir::BusOwner::ESP);
  unit.output.clear();
  receive(unit, {7, 0xF3});
  CHECK(display.output.empty()); // The ACK to the ESP is not mirrored.
  CHECK(unit.output == display_poll && component.bus_owner_ == TestComfoAir::BusOwner::PROXY);
  receive(unit, unit_reply);
  receive(display, {7, 0xF3});

  // Queued commands go out in order, one per transaction. A newer level
  // replaces a queued level. The two resets stay separate, and the queue is bounded.
  receive(display, display_poll);
  component.set_level(1);
  component.set_level(2);
  component.set_comfort_temperature(21.5f);
  component.reset_filters();
  component.reset_errors();
  component.reset_errors();
  CHECK(component.queued_command_count_ == 4);
  const uint8_t extra[] = {0};
  CHECK(!component.send_control_command_(0x9F, extra, sizeof(extra)));
  receive(unit, unit_reply);
  receive(display, {7, 0xF3});
  const std::vector<std::vector<uint8_t>> expected = {
      set_level_frame(2),
      frame_of(CMD_SET_COMFORT_TEMPERATURE, {83}),
      frame_of(CMD_RESET_AND_SELF_TEST, {0, 0, 0, 1}),
      frame_of(CMD_RESET_AND_SELF_TEST, {1, 0, 0, 0}),
  };
  for (const auto &frame : expected)
  {
    CHECK(after_quiet_window() == frame);
    component.loop();
    CHECK(unit.output == frame); // Nothing more until the ACK.
    receive(unit, {7, 0xF3});
  }
  CHECK(component.queued_command_count_ == 0 && after_quiet_window().empty());

  // A command that waits too long is dropped with a warning.
  receive(display, display_poll);
  component.set_level(0);
  CHECK(component.queued_command_count_ == 1);
  component.queued_commands_[0].queued_at = esphome::millis() - 6000;
  receive(unit, unit_reply);
  receive(display, {7, 0xF3});
  CHECK(after_quiet_window().empty() && component.queued_command_count_ == 0);

  // A full display transaction still works after all of this.
  display_transaction();

  // An intermediate ACK must not hand an ESP poll's reply to a waiting display.
  unit.output.clear();
  display.output.clear();
  component.update_counter_ = 3;
  component.update();
  CHECK(component.bus_owner_ == TestComfoAir::BusOwner::ESP);
  receive(display, display_poll);
  unit.output.clear();
  receive(unit, {7, 0xF3});
  CHECK(component.bus_owner_ == TestComfoAir::BusOwner::ESP);
  CHECK(unit.output.empty() && display.output.empty());
  receive(unit, unit_reply);
  std::vector<uint8_t> ack_and_poll_frame = {7, 0xF3};
  ack_and_poll_frame.insert(ack_and_poll_frame.end(), display_poll.begin(), display_poll.end());
  CHECK(unit.output == ack_and_poll_frame && display.output.empty());
  CHECK(component.bus_owner_ == TestComfoAir::BusOwner::PROXY);
  // The same ACK/reply sequence keeps the display's ownership until its reply.
  receive(unit, {7, 0xF3});
  CHECK(component.bus_owner_ == TestComfoAir::BusOwner::PROXY);
  receive(unit, unit_reply);
  CHECK(component.bus_owner_ == TestComfoAir::BusOwner::IDLE);
  std::vector<uint8_t> display_ack_and_reply = {7, 0xF3};
  display_ack_and_reply.insert(display_ack_and_reply.end(), unit_reply.begin(), unit_reply.end());
  CHECK(display.output == display_ack_and_reply);
  receive(display, {7, 0xF3});
}

// Synthetic fixtures based on registers.h; these are not captured unit traffic.
inline void run_decoder_tests()
{
  using namespace esphome;
  TestUART uart;
  TestComfoAir component;
  component.set_uart_parent(&uart);
  auto decode = [&](uint8_t command, std::initializer_list<uint8_t> payload)
  {
    std::vector<uint8_t> message{0, command, uint8_t(payload.size())};
    message.insert(message.end(), payload.begin(), payload.end());
    CHECK(component.parseRxMessage_(message.data()));
  };
  // Every supported response rejects each shorter length before reading fields.
  const std::pair<uint8_t, uint8_t> minimums[] = {{RES_GET_BOOTLOADER_VERSION, 3},
                                                  {RES_GET_FIRMWARE_VERSION, 3},
                                                  {RES_GET_CONNECTOR_BOARD_VERSION, 2},
                                                  {RES_GET_FAN_STATUS, 6},
                                                  {RES_GET_VALVE_STATUS, 4},
                                                  {RES_GET_TEMPERATURE_STATUS, 4},
                                                  {RES_GET_BYPASS_CONTROL_STATUS, 7},
                                                  {RES_GET_SENSOR_DATA, 1},
                                                  {RES_GET_VENTILATION_LEVEL, 12},
                                                  {RES_GET_FAULTS, 9},
                                                  {RES_GET_TEMPERATURES, 9},
                                                  {RES_GET_STATUS, 11},
                                                  {RES_GET_OPERATION_HOURS, 20},
                                                  {RES_GET_PREHEATING_STATUS, 6},
                                                  {RES_GET_TIME_DELAY, 8}};
  for (const auto &entry : minimums)
  {
    for (uint8_t length = 0; length < entry.second; length++)
    {
      // Deliberately exact-sized storage: sanitizers catch reads past the payload.
      std::vector<uint8_t> message(3 + length, 0);
      message[1] = entry.first;
      message[2] = length;
      CHECK(!component.parseRxMessage_(message.data()));
    }
  }
  // Versions arrive after dump_config at boot; each is logged once on arrival.
  CHECK(!component.bootloader_version_received_ && !component.firmware_version_received_ &&
        !component.connector_board_version_received_);
  decode(RES_GET_BOOTLOADER_VERSION, {3, 70, 32});
  decode(RES_GET_FIRMWARE_VERSION, {3, 71, 33});
  decode(RES_GET_CONNECTOR_BOARD_VERSION, {2, 12});
  CHECK(component.bootloader_version_[1] == 70);
  CHECK(component.firmware_version_[2] == 33);
  CHECK(component.connector_board_version_[1] == 12);
  CHECK(component.bootloader_version_received_ && component.firmware_version_received_ &&
        component.connector_board_version_received_);

  sensor::Sensor intake, exhaust, intake_rpm, exhaust_rpm;
  component.intake_fan_speed = &intake;
  component.exhaust_fan_speed = &exhaust;
  component.intake_fan_speed_rpm = &intake_rpm;
  component.exhaust_fan_speed_rpm = &exhaust_rpm;
  decode(RES_GET_FAN_STATUS, {35, 45, 0x03, 0xE8, 0x07, 0xD0});
  CHECK(intake.state == 35 && exhaust.state == 45);
  CHECK(intake_rpm.state == 1875 && exhaust_rpm.state == 937);
  decode(RES_GET_FAN_STATUS, {0, 0, 0, 0, 0, 0});
  CHECK(intake_rpm.state == 0 && exhaust_rpm.state == 0);

  sensor::Sensor bypass, bypass_current, preheat_current;
  binary_sensor::BinarySensor bypass_open, preheat_open;
  component.bypass_valve = &bypass;
  component.bypass_valve_open = &bypass_open;
  component.preheating_state = &preheat_open;
  component.motor_current_bypass = &bypass_current;
  component.motor_current_preheating = &preheat_current;
  decode(RES_GET_VALVE_STATUS, {100, 1, 12, 34});
  CHECK(bypass.state == 100 && bypass_open.state && preheat_open.state);
  CHECK(bypass_current.state == 12 && preheat_current.state == 34);
  decode(RES_GET_VALVE_STATUS, {0, 2, 0, 0});
  CHECK(!bypass_open.state && preheat_open.state); // Unknown must not become closed.

  sensor::Sensor factor, step, correction;
  binary_sensor::BinarySensor summer;
  component.bypass_factor = &factor;
  component.bypass_step = &step;
  component.bypass_correction = &correction;
  component.summer_mode = &summer;
  decode(RES_GET_BYPASS_CONTROL_STATUS, {0, 0, 10, 20, 30, 0, 1});
  CHECK(factor.state == 10 && step.state == 20 && correction.state == 30);
  CHECK(summer.state);

  sensor::Sensor outside, supply, returning, exiting, enthalpy, ewt, reheating, hood;
  component.outside_air_temperature = &outside;
  component.supply_air_temperature = &supply;
  component.return_air_temperature = &returning;
  component.exhaust_air_temperature = &exiting;
  component.enthalpy_temperature = &enthalpy;
  component.ewt_temperature = &ewt;
  component.reheating_temperature = &reheating;
  component.kitchen_hood_temperature = &hood;
  decode(RES_GET_TEMPERATURE_STATUS, {0, 40, 80, 81});
  CHECK(outside.state == -20 && supply.state == 0);
  CHECK(returning.state == 20 && exiting.state == 20.5f);
  decode(RES_GET_SENSOR_DATA, {90});
  CHECK(std::isnan(enthalpy.state)); // No status baseline yet.
  // Presence is decoded independently of an optional enthalpy_present entity.
  CHECK(component.enthalpy_present == nullptr);
  decode(RES_GET_STATUS, {0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0});
  decode(RES_GET_SENSOR_DATA, {0});
  CHECK(std::isnan(enthalpy.state)); // Absent must not appear as -20 degrees.
  decode(RES_GET_STATUS, {0, 0, 1, 1, 0, 0, 0, 0, 0, 1, 0});
  decode(RES_GET_SENSOR_DATA, {0});
  CHECK(enthalpy.state == -20); // Zero is a valid reading when a sensor is present.
  decode(RES_GET_SENSOR_DATA, {90});
  CHECK(enthalpy.state == 25);
  decode(RES_GET_STATUS, {0, 0, 1, 1, 0, 0, 0, 0, 0, 2, 0});
  CHECK(std::isnan(enthalpy.state)); // Exchanger without sensor clears the old reading.
  decode(RES_GET_SENSOR_DATA, {90});
  CHECK(std::isnan(enthalpy.state));
  decode(RES_GET_STATUS, {0, 0, 1, 1, 0, 0, 0, 0, 0, 1, 0});
  decode(RES_GET_SENSOR_DATA, {90});
  CHECK(enthalpy.state == 25); // Recovery after a valid presence response.
  decode(RES_GET_STATUS, {0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0});
  CHECK(std::isnan(enthalpy.state));
  decode(RES_GET_TEMPERATURES, {82, 42, 62, 84, 86, 0x7F, 88, 90, 92});
  CHECK(component.target_temperature == 21 && component.current_temperature == 22);
  CHECK(outside.state == 1 && supply.state == 11 && returning.state == 22);
  CHECK(exiting.state == 23 && ewt.state == 24 && reheating.state == 25 && hood.state == 26);
  decode(RES_GET_TEMPERATURES, {80, 0, 0, 0, 0, 0, 0, 0, 0});
  CHECK(outside.state == 1 && returning.state == 22); // Presence mask gates updates.

  sensor::Sensor return_level, supply_level, ventilation;
  binary_sensor::BinarySensor supply_active;
  component.return_air_level = &return_level;
  component.supply_air_level = &supply_level;
  component.ventilation_level = &ventilation;
  component.supply_fan_active = &supply_active;
  comfoair::ComfoAirNumber fan_numbers[8];
  component.return_air_level_absent = &fan_numbers[0];
  component.return_air_level_low = &fan_numbers[1];
  component.return_air_level_medium = &fan_numbers[2];
  component.return_air_level_high = &fan_numbers[3];
  component.supply_air_level_absent = &fan_numbers[4];
  component.supply_air_level_low = &fan_numbers[5];
  component.supply_air_level_medium = &fan_numbers[6];
  component.supply_air_level_high = &fan_numbers[7];
  decode(RES_GET_VENTILATION_LEVEL, {15, 35, 50, 16, 36, 51, 40, 41, 2, 1, 70, 71});
  CHECK(return_level.state == 40 && supply_level.state == 41 && ventilation.state == 1);
  CHECK(supply_active.state && component.fan_mode == climate::CLIMATE_FAN_LOW);
  const int expected_numbers[] = {15, 35, 50, 70, 16, 36, 51, 71};
  for (int i = 0; i < 8; ++i)
    CHECK(fan_numbers[i].state == expected_numbers[i]);
  const climate::ClimateFanMode modes[] = {climate::CLIMATE_FAN_AUTO, climate::CLIMATE_FAN_QUIET,
                                           climate::CLIMATE_FAN_LOW, climate::CLIMATE_FAN_MEDIUM,
                                           climate::CLIMATE_FAN_HIGH};
  for (uint8_t level = 0; level < 5; ++level)
  {
    decode(RES_GET_VENTILATION_LEVEL, {15, 35, 50, 15, 35, 50, 35, 35, level, 1, 70, 70});
    CHECK(ventilation.state == static_cast<int>(level) - 1);
    CHECK(component.fan_mode == modes[level]);
    CHECK(component.mode == climate::CLIMATE_MODE_FAN_ONLY);
    uart.output.clear();
    auto call = component.make_call();
    call.set_fan_mode(modes[level]);
    component.control(call);
    CHECK(uart.output == std::vector<uint8_t>({7, 0xF0, 0, CMD_SET_LEVEL, 1, level,
                                               uint8_t(0xAD + CMD_SET_LEVEL + 1 + level), 7, 0x0F}));
  }
  // Off, the fan mode used for Absent before Quiet, still selects Absent.
  uart.output.clear();
  auto legacy_off = component.make_call();
  legacy_off.set_fan_mode(climate::CLIMATE_FAN_OFF);
  component.control(legacy_off);
  CHECK(uart.output ==
        std::vector<uint8_t>({7, 0xF0, 0, CMD_SET_LEVEL, 1, 1, uint8_t(0xAD + CMD_SET_LEVEL + 1 + 1), 7, 0x0F}));
  uart.output.clear();
  auto call = component.make_call();
  call.set_target_temperature(21.5f);
  component.control(call);
  CHECK(uart.output == std::vector<uint8_t>({7, 0xF0, 0, CMD_SET_COMFORT_TEMPERATURE, 1, 83,
                                             uint8_t(0xAD + CMD_SET_COMFORT_TEMPERATURE + 1 + 83), 7, 0x0F}));
  // Values just below a half step round to it instead of truncating down.
  uart.output.clear();
  component.set_comfort_temperature(21.49f);
  CHECK(uart.output == std::vector<uint8_t>({7, 0xF0, 0, CMD_SET_COMFORT_TEMPERATURE, 1, 83,
                                             uint8_t(0xAD + CMD_SET_COMFORT_TEMPERATURE + 1 + 83), 7, 0x0F}));
  uart.output.clear();
  component.set_comfort_temperature(21.2f);
  CHECK(uart.output == std::vector<uint8_t>({7, 0xF0, 0, CMD_SET_COMFORT_TEMPERATURE, 1, 82,
                                             uint8_t(0xAD + CMD_SET_COMFORT_TEMPERATURE + 1 + 82), 7, 0x0F}));
  uart.output.clear();
  component.set_level(-1);
  component.set_level(5);
  component.set_comfort_temperature(11.5f);
  component.set_comfort_temperature(29.5f);
  CHECK(uart.output.empty());

  text_sensor::TextSensor filter, type, size, valve, frost_level;
  binary_sensor::BinarySensor full, preheat_active, frost_active, preheat_present, bypass_present;
  binary_sensor::BinarySensor fireplace, kitchen, postheat, pwm, p10, p17, p18, p90, p97;
  component.filter_status = &filter;
  component.filter_status_full = &full;
  decode(RES_GET_FAULTS, {0, 0, 0, 0, 0, 0, 0, 0, 1});
  CHECK(filter.state == "Full" && full.state);
  decode(RES_GET_FAULTS, {0, 0, 0, 0, 0, 0, 0, 0, 2});
  CHECK(filter.state == "Unknown" && full.state);
  decode(RES_GET_FAULTS, {0, 0, 0, 0, 0, 0, 0, 0, 0});
  CHECK(filter.state == "Ok" && !full.state);

  // Fault bits: A1-A8 (byte 0), E1-E8 (byte 1), EA1-EA8 (byte 9), A9-A15 and A0 (byte 13).
  // The 0xFF filler after the payload shows reads past the declared length.
  auto decode_in_buffer = [&](uint8_t command, std::initializer_list<uint8_t> payload)
  {
    std::vector<uint8_t> message(comfoair::MAX_MESSAGE_SIZE, 0xFF);
    message[0] = 0;
    message[1] = command;
    message[2] = uint8_t(payload.size());
    std::copy(payload.begin(), payload.end(), message.begin() + 3);
    component.parseRxMessage_(message.data());
  };
  text_sensor::TextSensor errors;
  component.error_status = &errors;
  decode_in_buffer(RES_GET_FAULTS, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
  CHECK(errors.state == "None");
  decode_in_buffer(RES_GET_FAULTS, {0x81, 0x02, 0, 0, 0, 0, 0, 0, 0, 0x04, 0, 0, 0, 0xC1, 0, 0, 0});
  CHECK(errors.state == "A1, A8, E2, EA3, A9, A15, A0");
  decode_in_buffer(RES_GET_FAULTS, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x01, 0, 0, 0});
  CHECK(errors.state == "A9");
  decode_in_buffer(RES_GET_FAULTS, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x40, 0, 0, 0});
  CHECK(errors.state == "A15");
  decode_in_buffer(RES_GET_FAULTS, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80, 0, 0, 0});
  CHECK(errors.state == "A0");
  // Without the optional bytes, EA and high A are not read.
  decode_in_buffer(RES_GET_FAULTS, {0, 0x01, 0, 0, 0, 0, 0, 0, 0, 0x01});
  CHECK(errors.state == "E1, EA1");
  decode_in_buffer(RES_GET_FAULTS, {0x01, 0, 0, 0, 0, 0, 0, 0, 0});
  CHECK(errors.state == "A1" && filter.state == "Ok" && !full.state);

  // A short fault payload in a valid frame gets an ACK but changes no state.
  for (uint8_t length : {0, 8})
  {
    const std::vector<uint8_t> payload(length, 0x01);
    uart.output.clear();
    component.write_command_(RES_GET_FAULTS, payload.data(), length);
    uart.input.assign(uart.output.begin(), uart.output.end());
    uart.output.clear();
    component.loop();
    CHECK(uart.output == std::vector<uint8_t>({7, 0xF3}));
    CHECK(errors.state == "A1" && filter.state == "Ok" && !full.state);
  }

  // The reset buttons send command 0xDB with different payloads.
  component.panel_reply_at_ = 0; // The frames fed back above count as a wall panel.
  comfoair::ComfoAirFilterResetButton filter_reset;
  comfoair::ComfoAirErrorResetButton error_reset;
  component.set_filter_reset(&filter_reset);
  component.set_error_reset(&error_reset);
  uart.output.clear();
  filter_reset.press();
  CHECK(uart.output == std::vector<uint8_t>({7, 0xF0, 0, CMD_RESET_AND_SELF_TEST, 4, 0, 0, 0, 1,
                                             uint8_t(0xAD + CMD_RESET_AND_SELF_TEST + 4 + 1), 7, 0x0F}));
  uart.output.clear();
  error_reset.press();
  CHECK(uart.output == std::vector<uint8_t>({7, 0xF0, 0, CMD_RESET_AND_SELF_TEST, 4, 1, 0, 0, 0,
                                             uint8_t(0xAD + CMD_RESET_AND_SELF_TEST + 4 + 1), 7, 0x0F}));

  // Update slot 5 polls the faults when only error_status is configured.
  {
    TestUART poll_uart;
    TestComfoAir poller;
    poller.set_uart_parent(&poll_uart);
    poller.update_counter_ = 5;
    poller.update();
    CHECK(poll_uart.output.empty());
    text_sensor::TextSensor only_errors;
    poller.error_status = &only_errors;
    poller.update_counter_ = 5;
    poller.update();
    CHECK(poll_uart.output ==
          std::vector<uint8_t>({7, 0xF0, 0, CMD_GET_FAULTS, 0, uint8_t(0xAD + CMD_GET_FAULTS), 7, 0x0F}));
  }
  component.type = &type;
  component.size = &size;
  component.preheating_present = &preheat_present;
  component.bypass_present = &bypass_present;
  component.fireplace_present = &fireplace;
  component.kitchen_hood_present = &kitchen;
  component.postheating_present = &postheat;
  component.postheating_pwm_mode_present = &pwm;
  component.p10_active = &p10;
  component.p17_active = &p17;
  component.p18_active = &p18;
  component.p90_active = &p90;
  component.p97_active = &p97;
  decode(RES_GET_STATUS, {1, 1, 1, 1, 0x47, 0, 0x81, 1, 0x81, 0, 0});
  CHECK(type.state == "Left");
  CHECK(preheat_present.state && bypass_present.state && fireplace.state);
  CHECK(kitchen.state && postheat.state && pwm.state);
  CHECK(p10.state && p17.state && p18.state && p90.state && p97.state);
  decode(RES_GET_STATUS, {0, 0, 2, 1, 0, 0, 0, 0, 0, 0, 0});
  CHECK(type.state == "Right" && !p10.state && !p97.state && !fireplace.state);

  sensor::Sensor hours[8];
  component.level0_hours = &hours[0];
  component.level1_hours = &hours[1];
  component.level2_hours = &hours[2];
  component.level3_hours = &hours[3];
  component.frost_protection_hours = &hours[4];
  component.preheating_hours = &hours[5];
  component.bypass_open_hours = &hours[6];
  component.filter_hours = &hours[7];
  decode(RES_GET_OPERATION_HOURS, {1, 2, 3, 0, 0, 4, 0, 1, 0, 1, 2, 2, 3, 3, 4, 4, 5, 2, 3, 4});
  const int expected_hours[] = {66051, 4, 256, 131844, 258, 515, 772, 1029};
  for (int i = 0; i < 8; ++i)
    CHECK(hours[i].state == expected_hours[i]);
  sensor::Sensor minutes;
  component.preheating_valve = &valve;
  component.preheating_active = &preheat_active;
  component.frost_protection_active = &frost_active;
  component.frost_protection_level = &frost_level;
  component.frost_protection_minutes = &minutes;
  decode(RES_GET_PREHEATING_STATUS, {1, 1, 1, 1, 2, 2});
  CHECK(valve.state == "Open" && preheat_active.state && frost_active.state);
  CHECK(minutes.state == 258 && frost_level.state == "NominalProtection");
  decode(RES_GET_PREHEATING_STATUS, {2, 0, 2, 0, 0, 99});
  CHECK(valve.state == "Unknown" && preheat_active.state && !frost_active.state);
  CHECK(frost_level.state == "Unknown");
  sensor::Sensor delays[8];
  component.bathroom_switch_on_delay_minutes = &delays[0];
  component.bathroom_switch_off_delay_minutes = &delays[1];
  component.l1_switch_off_delay_minutes = &delays[2];
  component.boost_ventilation_minutes = &delays[3];
  component.filter_warning_weeks = &delays[4];
  component.rf_high_time_short_minutes = &delays[5];
  component.rf_high_time_long_minutes = &delays[6];
  component.extractor_hood_switch_off_delay_minutes = &delays[7];
  decode(RES_GET_TIME_DELAY, {1, 2, 3, 4, 5, 6, 7, 8});
  for (int i = 0; i < 8; ++i)
    CHECK(delays[i].state == i + 1);
}

inline void run_control_tests()
{
  using namespace esphome;
  TestUART uart;
  TestComfoAir component;
  component.set_uart_parent(&uart);
  component.setup();
  auto decode = [&](uint8_t command, std::initializer_list<uint8_t> payload)
  {
    std::vector<uint8_t> message{0, command, uint8_t(payload.size())};
    message.insert(message.end(), payload.begin(), payload.end());
    CHECK(component.parseRxMessage_(message.data()));
  };
  // Fan only is the sole advertised mode, and it is published from the start.
  const auto traits = component.get_traits();
  CHECK(traits.supports_mode(climate::CLIMATE_MODE_FAN_ONLY));
  CHECK(!traits.supports_mode(climate::CLIMATE_MODE_OFF));
  CHECK(traits.supports_fan_mode(climate::CLIMATE_FAN_QUIET));
  CHECK(!traits.supports_fan_mode(climate::CLIMATE_FAN_OFF));
  CHECK(component.mode == climate::CLIMATE_MODE_FAN_ONLY);
  // The target is unknown until the unit reports it, not uninitialised memory.
  CHECK(std::isnan(component.target_temperature));

  // A climate-only configuration gets temperature in its first publication.
  // One captured reference keeps the callback in inline storage (no leak).
  struct
  {
    float current_temperature{NAN};
    climate::ClimateMode mode{climate::CLIMATE_MODE_OFF};
  } published;
  component.add_on_state_callback(
      [&published](climate::Climate &state)
      {
        published.current_temperature = state.current_temperature;
        published.mode = state.mode;
      });
  decode(RES_GET_TEMPERATURES, {82, 42, 62, 84, 86, 0x04, 88, 90, 92});
  CHECK(component.current_temperature == 22 && published.current_temperature == 22);
  CHECK(published.mode == climate::CLIMATE_MODE_FAN_ONLY);
  decode(RES_GET_TEMPERATURES, {82, 42, 62, 84, 86, 0x02, 88, 90, 92});
  CHECK(std::isnan(published.current_temperature));

  component.set_climate_use_supply_air(true);
  decode(RES_GET_TEMPERATURES, {82, 42, 62, 84, 86, 0x06, 88, 90, 92});
  CHECK(published.current_temperature == 11 && component.target_temperature == 21);
  decode(RES_GET_TEMPERATURES, {82, 42, 62, 84, 86, 0x04, 88, 90, 92});
  CHECK(std::isnan(published.current_temperature) && component.target_temperature == 21);
  decode(RES_GET_TEMPERATURES, {82, 42, 64, 84, 86, 0x02, 88, 90, 92});
  CHECK(published.current_temperature == 12);
  {
    // The climate shows the source sensor's filtered state, not the raw half degree.
    sensor::Sensor *previous = component.supply_air_temperature;
    sensor::Sensor smoothed;
    sensor::SlidingWindowMovingAverageFilter average(2, 1, 1);
    smoothed.add_filter(&average);
    component.supply_air_temperature = &smoothed;
    decode(RES_GET_TEMPERATURES, {82, 42, 62, 84, 86, 0x02, 88, 90, 92});
    CHECK(smoothed.state == 11 && published.current_temperature == 11);
    decode(RES_GET_TEMPERATURES, {82, 42, 63, 84, 86, 0x02, 88, 90, 92});
    CHECK(smoothed.state == 11.25f && published.current_temperature == 11.25f);
    component.supply_air_temperature = previous;
  }
  component.set_comfort_temperature(NAN);
  CHECK(uart.output.empty());

  // One exposed tuning control preserves all seven other device settings.
  comfoair::ComfoAirNumber low;
  low.traits.set_min_value(15);
  low.traits.set_max_value(95);
  low.traits.set_step(1);
  component.set_return_air_level_low(&low);
  low.make_call().set_value(40).perform();
  CHECK(uart.output.empty()); // No write before the baseline arrives.
  decode(RES_GET_VENTILATION_LEVEL, {16, 36, 51, 17, 37, 52, 36, 37, 2, 1, 71, 72});
  low.make_call().set_value(40).perform();
  CHECK(low.state == 36); // Only device readback changes the displayed state.
  const std::vector<uint8_t> tuning = {7,    0xF0, 0,   CMD_SET_VENTILATION_LEVEL, 9, 16, 40, 51, 17, 37, 52, 71, 72, 0,
                                       0xE9, 7,    0x0F};
  CHECK(uart.output == tuning);
  uart.output.clear();
  component.update(); // Read back promptly, rather than waiting a complete cycle.
  CHECK(uart.output == std::vector<uint8_t>({7, 0xF0, 0, CMD_GET_VENTILATION_LEVEL, 0, 0x7A, 7, 0x0F}));
  decode(RES_GET_VENTILATION_LEVEL, {16, 40, 51, 17, 37, 52, 40, 37, 2, 1, 71, 72});
  CHECK(low.state == 40);

  // Unit size is confirmed by status, never by the act of queuing a write.
  text_sensor::TextSensor size;
  component.size = &size;
  decode(RES_GET_STATUS, {1, 1, 1, 1, 0x47, 0, 0, 0, 0, 0, 0});
  CHECK(size.state == "Large");
  CHECK(component.set_unit_size(2));
  CHECK(size.state == "Large");
  uart.output.clear();
  component.update();
  CHECK(uart.output == std::vector<uint8_t>({7, 0xF0, 0, CMD_GET_STATUS, 0, 0x82, 7, 0x0F}));
  decode(RES_GET_STATUS, {1, 1, 1, 2, 0x47, 0, 0, 0, 0, 0, 0});
  CHECK(size.state == "Small");

  // The select writes by index (SelectCall's path); unknown options never reach it.
  comfoair::ComfoAirSizeSelect size_select;
  size_select.traits.set_options({"Large", "Small"});
  component.set_size_select(&size_select);
  CHECK(size_select.active_index().value_or(9) == 1);
  uart.output.clear();
  size_select.make_call().set_option("Large").perform();
  CHECK(uart.output == std::vector<uint8_t>({7, 0xF0, 0, CMD_SET_STATUS, 8, 1, 1, 1, 1, 0x47, 0, 0, 0,
                                             uint8_t(0xAD + CMD_SET_STATUS + 8 + 1 + 1 + 1 + 1 + 0x47), 7, 0x0F}));
  CHECK(size_select.active_index().value_or(9) == 1); // shown as changed only after readback
  uart.output.clear();
  size_select.make_call().set_option("Medium").perform();
  CHECK(uart.output.empty());

  // Silence invalidates live numeric data and blocks installer writes.
  sensor::Sensor temperature, supply, age;
  binary_sensor::BinarySensor connected;
  component.return_air_temperature = &temperature;
  component.supply_air_temperature = &supply;
  component.set_response_age(&age);
  component.set_connected(&connected);
  temperature.publish_state(22);
  component.set_communication_timeout(1000);
  component.last_valid_response_ = millis() - 2000;
  component.last_health_check_ = millis() - 1000;
  component.check_communication_();
  CHECK(!connected.state && std::isnan(temperature.state));
  CHECK(std::isnan(component.current_temperature) && age.state >= 2);
  uart.output.clear();
  CHECK(!component.set_unit_size(1));
  low.make_call().set_value(45).perform();
  CHECK(uart.output.empty());
  // Noise or a short response cannot turn connectivity back on.
  uint8_t short_response[] = {0, RES_GET_STATUS, 0};
  CHECK(!component.parseRxMessage_(short_response));
  decode(RES_GET_TEMPERATURES, {82, 42, 62, 84, 86, 0x06, 88, 90, 92});
  component.last_health_check_ = millis() - 1000;
  component.check_communication_();
  CHECK(connected.state && component.current_temperature == 11);
  CHECK(temperature.state == 22 && supply.state == 11);

  // A motor-current sensor alone must request its source response.
  TestUART motor_uart;
  TestComfoAir motor;
  sensor::Sensor current;
  motor.set_uart_parent(&motor_uart);
  motor.motor_current_bypass = &current;
  motor.update_counter_ = 1;
  motor.update();
  CHECK(motor_uart.output == std::vector<uint8_t>({7, 0xF0, 0, CMD_GET_VALVE_STATUS, 0, 0xBA, 7, 0x0F}));
}

// Builds the wire frame the component must send for a write command.
inline std::vector<uint8_t> expected_frame(uint8_t command, std::initializer_list<uint8_t> payload)
{
  std::vector<uint8_t> frame{7, 0xF0, 0, command, uint8_t(payload.size())};
  unsigned sum = 0xAD + command + payload.size();
  for (uint8_t byte : payload)
  {
    frame.push_back(byte);
    if (byte == 7)
      frame.push_back(7);
    sum += byte;
  }
  frame.push_back(uint8_t(sum));
  if (uint8_t(sum) == 7)
    frame.push_back(7);
  frame.push_back(7);
  frame.push_back(0x0F);
  return frame;
}

// Writable settings, fault history, versions and the efficiency calculation.
inline void run_extension_tests()
{
  using namespace esphome;
  auto make_decoder = [](TestComfoAir &component)
  {
    return [&component](uint8_t command, std::initializer_list<uint8_t> payload)
    {
      std::vector<uint8_t> message{0, command, uint8_t(payload.size())};
      message.insert(message.end(), payload.begin(), payload.end());
      CHECK(component.parseRxMessage_(message.data()));
    };
  };

  {
    // Replies the component does not decode are not handled, also when more
    // kinds arrive than are remembered for the change log.
    TestComfoAir component;
    for (int round = 0; round < 2; ++round)
    {
      for (uint8_t command = 0x20; command < 0x20 + 2 * 20; command += 2) // None decoded.
      {
        std::vector<uint8_t> message{0, command, 3, uint8_t(round), 0x07, 0xFF};
        CHECK(!component.parseRxMessage_(message.data()));
      }
    }
    std::vector<uint8_t> empty{0, 0x3C, 0};
    CHECK(!component.parseRxMessage_(empty.data()));
  }

  {
    // RS232 mode: only the documented modes are sent; reply 0x9C is
    // remembered but stays undecoded.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    CHECK(component.rs232_mode() == -1);
    CHECK(!component.set_rs232_mode(2));
    CHECK(uart.output.empty());
    CHECK(component.set_rs232_mode(3));
    CHECK(uart.output == expected_frame(CMD_SET_RS232_MODE, {3}));
    std::vector<uint8_t> reply{0, RES_SET_RS232_MODE, 1, 3};
    CHECK(!component.parseRxMessage_(reply.data()));
    CHECK(component.rs232_mode() == 3);
  }

  {
    // Fan levels: absent may be 0, each level has its own range, and every
    // level stays above the one below (like the ComfoSense).
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    auto decode = make_decoder(component);
    comfoair::ComfoAirNumber supply_absent;
    supply_absent.traits.set_min_value(0);
    supply_absent.traits.set_max_value(100);
    supply_absent.traits.set_step(1);
    component.set_supply_air_level_absent(&supply_absent);
    CHECK(!component.set_fan_level(1, 0, 0)); // No baseline yet.
    CHECK(uart.output.empty());
    decode(RES_GET_VENTILATION_LEVEL, {15, 25, 50, 15, 25, 50, 25, 25, 2, 1, 70, 70});
    supply_absent.make_call().set_value(0).perform();
    CHECK(uart.output == expected_frame(CMD_SET_VENTILATION_LEVEL, {15, 25, 50, 0, 25, 50, 70, 70, 0}));
    CHECK(supply_absent.state == 15); // Shown as changed only after readback.
    decode(RES_GET_VENTILATION_LEVEL, {15, 25, 50, 0, 25, 50, 25, 25, 2, 1, 70, 70});
    CHECK(supply_absent.state == 0);
    uart.output.clear();
    supply_absent.make_call().set_value(10).perform(); // 1..14 is not allowed.
    CHECK(uart.output.empty() && supply_absent.state == 0);
    CHECK(!component.set_fan_level(0, 1, 15)); // Low needs 16..98.
    CHECK(!component.set_fan_level(0, 1, 50)); // Low must stay below medium.
    CHECK(!component.set_fan_level(0, 0, 25)); // Absent must stay below low.
    CHECK(!component.set_fan_level(0, 2, 24.5f));
    CHECK(uart.output.empty());
    CHECK(component.set_fan_level(1, 1, 16)); // Supply absent is 0, so low has no lower bound but 16.
    CHECK(component.set_fan_level(0, 3, 100));
    CHECK(uart.output ==
          []
          {
            auto frames = expected_frame(CMD_SET_VENTILATION_LEVEL, {15, 25, 50, 0, 16, 50, 70, 70, 0});
            auto second = expected_frame(CMD_SET_VENTILATION_LEVEL, {15, 25, 50, 0, 16, 50, 100, 70, 0});
            frames.insert(frames.end(), second.begin(), second.end());
            return frames;
          }());
  }

  {
    // Without Auto: the fan mode is not offered, and a request for it sends nothing.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    component.set_climate_auto_fan_mode(false);
    component.setup();
    const auto traits = component.get_traits();
    CHECK(!traits.supports_fan_mode(climate::CLIMATE_FAN_AUTO));
    CHECK(traits.supports_fan_mode(climate::CLIMATE_FAN_QUIET) && traits.supports_fan_mode(climate::CLIMATE_FAN_LOW));
    uart.output.clear();
    component.make_call().set_fan_mode(climate::CLIMATE_FAN_AUTO).perform();
    CHECK(uart.output.empty());
  }

  {
    // Optional climate Off and a named Absent fan mode: Off stops both fans at
    // the absent level, any fan mode or Fan only brings the old values back.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    component.set_absent_fan_mode_name("Abwesend");
    component.set_climate_off_mode(true);
    component.setup();
    auto decode = make_decoder(component);
    const auto traits = component.get_traits();
    CHECK(traits.supports_mode(climate::CLIMATE_MODE_OFF) && traits.supports_mode(climate::CLIMATE_MODE_FAN_ONLY));
    CHECK(!traits.supports_fan_mode(climate::CLIMATE_FAN_QUIET) && traits.supports_fan_mode(climate::CLIMATE_FAN_AUTO));
    CHECK(traits.supports_custom_fan_mode("Abwesend"));
    auto level_frame = [](uint8_t level) { return expected_frame(CMD_SET_LEVEL, {level}); };
    auto join = [](std::vector<uint8_t> a, const std::vector<uint8_t> &b)
    {
      a.insert(a.end(), b.begin(), b.end());
      return a;
    };

    decode(RES_GET_VENTILATION_LEVEL, {20, 35, 50, 18, 36, 51, 35, 36, 3, 1, 70, 71});
    CHECK(component.mode == climate::CLIMATE_MODE_FAN_ONLY && component.fan_mode == climate::CLIMATE_FAN_MEDIUM);
    CHECK(!component.has_custom_fan_mode());

    auto off = component.make_call();
    off.set_mode(climate::CLIMATE_MODE_OFF);
    off.perform();
    CHECK(uart.output ==
          join(expected_frame(CMD_SET_VENTILATION_LEVEL, {0, 35, 50, 0, 36, 51, 70, 71, 0}), level_frame(1)));
    decode(RES_GET_VENTILATION_LEVEL, {0, 35, 50, 0, 36, 51, 0, 0, 1, 1, 70, 71});
    CHECK(component.mode == climate::CLIMATE_MODE_OFF);
    CHECK(component.get_custom_fan_mode() == "Abwesend");

    // Absent restores the last running values (20/18 %), then selects Absent.
    uart.output.clear();
    auto absent = component.make_call();
    absent.set_fan_mode("Abwesend");
    absent.perform();
    CHECK(uart.output ==
          join(expected_frame(CMD_SET_VENTILATION_LEVEL, {20, 35, 50, 18, 36, 51, 70, 71, 0}), level_frame(1)));
    decode(RES_GET_VENTILATION_LEVEL, {20, 35, 50, 18, 36, 51, 20, 18, 1, 1, 70, 71});
    CHECK(component.mode == climate::CLIMATE_MODE_FAN_ONLY && component.get_custom_fan_mode() == "Abwesend");

    // Already running: Absent only selects the level.
    uart.output.clear();
    absent.perform();
    CHECK(uart.output == level_frame(1));

    // After a restart while off, 15 % is used; Fan only restores without a level change.
    TestUART uart2;
    TestComfoAir fresh;
    fresh.set_uart_parent(&uart2);
    fresh.set_absent_fan_mode_name("Abwesend");
    fresh.set_climate_off_mode(true);
    fresh.setup();
    auto decode2 = make_decoder(fresh);
    decode2(RES_GET_VENTILATION_LEVEL, {0, 35, 50, 0, 36, 51, 0, 0, 1, 1, 70, 71});
    CHECK(fresh.mode == climate::CLIMATE_MODE_OFF);
    auto fan_only = fresh.make_call();
    fan_only.set_mode(climate::CLIMATE_MODE_FAN_ONLY);
    fan_only.perform();
    CHECK(uart2.output == expected_frame(CMD_SET_VENTILATION_LEVEL, {15, 35, 50, 15, 36, 51, 70, 71, 0}));
    decode2(RES_GET_VENTILATION_LEVEL, {15, 35, 50, 15, 36, 51, 15, 15, 1, 1, 70, 71});
    CHECK(fresh.mode == climate::CLIMATE_MODE_FAN_ONLY);

    // Absent at 0 % without the Off option stays Fan only (default component).
    TestComfoAir plain;
    plain.set_uart_parent(&uart2);
    plain.setup();
    auto decode3 = make_decoder(plain);
    decode3(RES_GET_VENTILATION_LEVEL, {0, 35, 50, 0, 36, 51, 0, 0, 1, 1, 70, 71});
    CHECK(plain.mode == climate::CLIMATE_MODE_FAN_ONLY && plain.fan_mode == climate::CLIMATE_FAN_QUIET);
  }

  {
    // Without a proxy, a command right after another waits in the queue until
    // the pause is over; polls wait too. The unit dropped a level command sent
    // directly after new fan levels, so the level waits until the unit reports
    // the new fan levels.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    component.set_climate_off_mode(true);
    component.setup();
    component.control_gap_ms_ = 500;
    auto decode = make_decoder(component);
    decode(RES_GET_VENTILATION_LEVEL, {15, 35, 50, 15, 36, 51, 35, 36, 3, 1, 70, 71});
    uart.output.clear();
    auto off = component.make_call();
    off.set_mode(climate::CLIMATE_MODE_OFF);
    off.perform();
    CHECK(uart.output == expected_frame(CMD_SET_VENTILATION_LEVEL, {0, 35, 50, 0, 36, 51, 70, 71, 0}));
    CHECK(component.queued_command_count_ == 0);
    component.loop();
    component.update();
    CHECK(uart.output == expected_frame(CMD_SET_VENTILATION_LEVEL, {0, 35, 50, 0, 36, 51, 70, 71, 0}));
    component.control_gap_ms_ = 1; // The pause is over.
    esphome::delay(2);
    uart.output.clear();
    component.loop();
    CHECK(uart.output.empty()); // Fan levels not confirmed yet.
    decode(RES_GET_VENTILATION_LEVEL, {0, 35, 50, 0, 36, 51, 35, 36, 3, 1, 70, 71});
    esphome::delay(2);
    component.loop();
    CHECK(uart.output == expected_frame(CMD_SET_LEVEL, {1}));
    CHECK(component.queued_command_count_ == 0);

    // A level held for fan levels the unit never takes goes out after the retries.
    uart.output.clear();
    esphome::delay(2);
    auto high = component.make_call();
    high.set_fan_mode(climate::CLIMATE_FAN_HIGH);
    high.perform();
    const auto restore = expected_frame(CMD_SET_VENTILATION_LEVEL, {15, 35, 50, 15, 36, 51, 70, 71, 0});
    CHECK(uart.output == restore);
    const std::initializer_list<uint8_t> stopped = {0, 35, 50, 0, 36, 51, 0, 0, 1, 1, 70, 71};
    for (int attempt = 0; attempt < 4; ++attempt)
    {
      uart.output.clear();
      component.fan_levels_written_at_ = esphome::millis() - 2000;
      decode(RES_GET_VENTILATION_LEVEL, stopped);
      esphome::delay(2);
      component.loop();
      component.loop();
      CHECK(uart.output == (attempt < 3 ? restore : expected_frame(CMD_SET_LEVEL, {4})));
    }
  }

  {
    // Fan levels the unit does not report afterwards are sent again, at most three times.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    auto decode = make_decoder(component);
    const std::initializer_list<uint8_t> old_levels = {0, 25, 50, 0, 25, 50, 0, 0, 1, 1, 70, 70};
    decode(RES_GET_VENTILATION_LEVEL, old_levels);
    CHECK(component.set_fan_level(1, 0, 15));
    const auto written = expected_frame(CMD_SET_VENTILATION_LEVEL, {0, 25, 50, 15, 25, 50, 70, 70, 0});
    CHECK(uart.output == written);
    uart.output.clear();
    decode(RES_GET_VENTILATION_LEVEL, old_levels); // Reply to an older poll: no resend.
    CHECK(uart.output.empty());
    for (int attempt = 0; attempt < 3; ++attempt)
    {
      component.fan_levels_written_at_ = esphome::millis() - 2000;
      decode(RES_GET_VENTILATION_LEVEL, old_levels);
      CHECK(uart.output == written);
      uart.output.clear();
    }
    // The cache keeps the values written, so another change builds on them.
    CHECK(component.set_fan_level(0, 0, 15));
    CHECK(uart.output == expected_frame(CMD_SET_VENTILATION_LEVEL, {15, 25, 50, 15, 25, 50, 70, 70, 0}));
    uart.output.clear();
    decode(RES_GET_VENTILATION_LEVEL, {15, 25, 50, 15, 25, 50, 15, 15, 1, 1, 70, 70});
    component.fan_levels_written_at_ = esphome::millis() - 2000;
    decode(RES_GET_VENTILATION_LEVEL, {15, 25, 50, 15, 25, 50, 15, 15, 1, 1, 70, 70});
    CHECK(uart.output.empty()); // Confirmed: no further check.
  }

  {
    // Without a proxy, the ESP sends in the pause after a reply to the wall
    // panel, one frame per pause, and at once when the panel is silent.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    component.setup();
    auto decode = make_decoder(component);
    decode(RES_GET_VENTILATION_LEVEL, {15, 35, 50, 15, 36, 51, 35, 36, 3, 1, 70, 71});
    const auto panel_reply = expected_frame(RES_GET_TEMPERATURES, {60, 80, 82, 64, 0, 0, 0, 0, 0});
    uart.input.insert(uart.input.end(), panel_reply.begin(), panel_reply.end());
    component.loop(); // Not asked for by the ESP: a reply to the panel.
    CHECK(component.panel_reply_at_ != 0);
    uart.output.clear();
    auto high = component.make_call();
    high.set_fan_mode(climate::CLIMATE_FAN_HIGH);
    high.perform();
    CHECK(uart.output.empty() && component.queued_command_count_ == 1); // Panel's ACK not over yet.
    component.panel_reply_at_ = esphome::millis() - 20;
    component.loop();
    CHECK(uart.output == expected_frame(CMD_SET_LEVEL, {4}));
    // The pause is used: the readback waits for the next one, and loop() sends it then.
    uart.output.clear();
    component.update_counter_ = 4;
    component.update();
    CHECK(uart.output.empty());
    uart.input.insert(uart.input.end(), panel_reply.begin(), panel_reply.end());
    component.loop(); // Reads the reply (and ACKs it).
    uart.output.clear();
    component.panel_reply_at_ = esphome::millis() - 20;
    component.loop();
    CHECK(uart.output == expected_frame(CMD_GET_VENTILATION_LEVEL, {})); // Readback of the level.
    // Too late in the pause: the panel polls again soon.
    uart.input.insert(uart.input.end(), panel_reply.begin(), panel_reply.end());
    component.loop();
    uart.output.clear();
    component.panel_reply_at_ = esphome::millis() - 150;
    component.update();
    component.loop();
    CHECK(uart.output.empty());
    // A silent panel does not hold the ESP back.
    component.panel_reply_at_ = esphome::millis() - 1100;
    component.loop();
    CHECK(!uart.output.empty());
  }

  {
    // Without a proxy, a control command waits for the reply to a running poll.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    component.setup();
    component.control_gap_ms_ = 500;
    auto decode = make_decoder(component);
    const std::initializer_list<uint8_t> medium = {15, 35, 50, 15, 36, 51, 35, 36, 3, 1, 70, 71};
    decode(RES_GET_VENTILATION_LEVEL, medium);
    CHECK(component.write_command_(CMD_GET_VENTILATION_LEVEL, nullptr, 0));
    uart.output.clear();
    auto high = component.make_call();
    high.set_fan_mode(climate::CLIMATE_FAN_HIGH);
    high.perform();
    CHECK(uart.output.empty() && component.queued_command_count_ == 1);
    const auto reply = expected_frame(RES_GET_VENTILATION_LEVEL, medium);
    uart.input.insert(uart.input.end(), reply.begin(), reply.end());
    component.loop(); // Reads the reply (and ACKs it).
    uart.output.clear();
    component.loop();
    CHECK(uart.output == expected_frame(CMD_SET_LEVEL, {4}));
  }

  {
    // A level the unit does not report afterwards is sent again, at most three times.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    component.setup();
    auto decode = make_decoder(component);
    const std::initializer_list<uint8_t> medium = {15, 35, 50, 15, 36, 51, 35, 36, 3, 1, 70, 71};
    decode(RES_GET_VENTILATION_LEVEL, medium);
    uart.output.clear();
    auto high = component.make_call();
    high.set_fan_mode(climate::CLIMATE_FAN_HIGH);
    high.perform();
    CHECK(uart.output == expected_frame(CMD_SET_LEVEL, {4}));
    uart.output.clear();
    decode(RES_GET_VENTILATION_LEVEL, medium); // Reply to an older poll: no resend.
    CHECK(uart.output.empty());
    for (int attempt = 0; attempt < 3; ++attempt)
    {
      component.level_written_at_ = esphome::millis() - 2000;
      decode(RES_GET_VENTILATION_LEVEL, medium);
      CHECK(uart.output == expected_frame(CMD_SET_LEVEL, {4}));
      uart.output.clear();
    }
    component.level_written_at_ = esphome::millis() - 2000;
    decode(RES_GET_VENTILATION_LEVEL, medium); // Retries used up.
    decode(RES_GET_VENTILATION_LEVEL, medium);
    CHECK(uart.output.empty());

    // A confirmed level ends the check; Auto is never checked.
    high.perform();
    uart.output.clear();
    component.level_written_at_ = esphome::millis() - 2000;
    decode(RES_GET_VENTILATION_LEVEL, {15, 35, 50, 15, 36, 51, 70, 71, 4, 1, 70, 71});
    decode(RES_GET_VENTILATION_LEVEL, medium);
    CHECK(uart.output.empty());
    auto automatic = component.make_call();
    automatic.set_fan_mode(climate::CLIMATE_FAN_AUTO);
    automatic.perform();
    uart.output.clear();
    component.level_written_at_ = esphome::millis() - 2000;
    decode(RES_GET_VENTILATION_LEVEL, medium);
    CHECK(uart.output.empty());
  }

  {
    // A reply within 1.5 s of a (re)sent level does not trigger a resend.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    component.setup();
    auto decode = make_decoder(component);
    const std::initializer_list<uint8_t> medium = {15, 35, 50, 15, 36, 51, 35, 36, 3, 1, 70, 71};
    decode(RES_GET_VENTILATION_LEVEL, medium);
    auto high = component.make_call();
    high.set_fan_mode(climate::CLIMATE_FAN_HIGH);
    high.perform();
    component.level_written_at_ = esphome::millis() - 2000;
    uart.output.clear();
    decode(RES_GET_VENTILATION_LEVEL, medium);
    CHECK(uart.output == expected_frame(CMD_SET_LEVEL, {4})); // First resend.
    uart.output.clear();
    component.level_written_at_ = esphome::millis() - 1000;
    decode(RES_GET_VENTILATION_LEVEL, medium);
    CHECK(uart.output.empty());
    component.level_written_at_ = esphome::millis() - 2000;
    decode(RES_GET_VENTILATION_LEVEL, medium);
    CHECK(uart.output == expected_frame(CMD_SET_LEVEL, {4}));
  }

  {
    // A readback after a write that gets no reply is asked again while the
    // write waits for its confirmation, and no longer once that timed out.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    component.setup();
    auto decode = make_decoder(component);
    decode(RES_GET_VENTILATION_LEVEL, {15, 35, 50, 15, 36, 51, 35, 36, 3, 1, 70, 71});
    CHECK(component.set_fan_level(1, 0, 20));
    component.update_counter_ = 4; // The cycle polls the level only in slot 3.
    const auto readback = expected_frame(CMD_GET_VENTILATION_LEVEL, {});
    uart.output.clear();
    component.update();
    CHECK(uart.output == readback);
    for (int attempt = 0; attempt < 5; ++attempt)
    {
      uart.output.clear();
      component.update(); // Too early: the normal cycle continues.
      CHECK(uart.output != readback);
      uart.output.clear();
      component.level_polled_at_ = esphome::millis() - 1100;
      component.update();
      CHECK(uart.output == readback);
    }
    component.fan_levels_written_at_ = esphome::millis() - 16000;
    uart.output.clear();
    component.level_polled_at_ = esphome::millis() - 1100;
    component.update();
    CHECK(uart.output != readback);
  }

  {
    // Temperatures are polled every 10 s between the cycle's slots, once
    // slot 4 has polled them; the cycle keeps its place meanwhile.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    component.setup();
    const auto temperatures = expected_frame(CMD_GET_TEMPERATURES, {});
    component.update_counter_ = 0;
    component.update();
    CHECK(component.temperatures_polled_at_ == 0 && component.update_counter_ == 1);
    component.update_counter_ = 4;
    uart.output.clear();
    component.update();
    CHECK(uart.output == temperatures && component.update_counter_ == 5);
    CHECK(component.temperatures_polled_at_ != 0);
    uart.output.clear();
    component.update(); // Too early: the cycle continues.
    CHECK(uart.output != temperatures && component.update_counter_ == 6);
    component.temperatures_polled_at_ = esphome::millis() - 10000;
    uart.output.clear();
    component.update();
    CHECK(uart.output == temperatures && component.update_counter_ == 6);
    CHECK(esphome::millis() - component.temperatures_polled_at_ < 1000);
  }

  {
    // A reply that comes too early to be checked does not end the readbacks
    // (seen on a unit: the next check then waited 10 s for the poll cycle).
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    component.setup();
    auto decode = make_decoder(component);
    decode(RES_GET_VENTILATION_LEVEL, {15, 35, 50, 15, 36, 51, 35, 36, 3, 1, 70, 71});
    CHECK(component.set_fan_level(1, 0, 20));
    component.update_counter_ = 4;
    const auto readback = expected_frame(CMD_GET_VENTILATION_LEVEL, {});
    component.update();
    decode(RES_GET_VENTILATION_LEVEL, {15, 35, 50, 15, 36, 51, 35, 36, 3, 1, 70, 71}); // Old levels, early.
    uart.output.clear();
    component.level_polled_at_ = esphome::millis() - 1100;
    component.update();
    CHECK(uart.output == readback);
    // A reply ends the readbacks.
    CHECK(component.set_fan_level(1, 0, 25));
    component.update();
    decode(RES_GET_VENTILATION_LEVEL, {15, 35, 50, 25, 36, 51, 35, 36, 3, 1, 70, 71});
    uart.output.clear();
    component.level_polled_at_ = esphome::millis() - 1100;
    component.update();
    CHECK(uart.output != readback);
  }

  {
    // Time delays are written as one block from the last reply.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    auto decode = make_decoder(component);
    comfoair::ComfoAirSettingNumber filter_weeks, bath_on;
    filter_weeks.traits.set_min_value(10);
    filter_weeks.traits.set_max_value(26);
    filter_weeks.traits.set_step(1);
    component.set_filter_warning_interval(&filter_weeks);
    component.set_bathroom_switch_on_delay(&bath_on);
    CHECK(!component.set_time_delay(comfoair::SETTING_FILTER_WARNING_INTERVAL, 20)); // No baseline yet.
    CHECK(uart.output.empty());
    decode(RES_GET_TIME_DELAY, {5, 30, 0, 60, 16, 10, 30, 7});
    CHECK(filter_weeks.state == 16 && bath_on.state == 5);
    filter_weeks.make_call().set_value(26).perform();
    CHECK(uart.output == expected_frame(CMD_SET_TIME_DELAY, {5, 30, 0, 60, 26, 10, 30, 7}));
    uart.output.clear();
    component.update(); // Read back promptly.
    CHECK(uart.output ==
          std::vector<uint8_t>({7, 0xF0, 0, CMD_GET_TIME_DELAY, 0, uint8_t(0xAD + CMD_GET_TIME_DELAY), 7, 0x0F}));
    uart.output.clear();
    CHECK(!component.set_time_delay(comfoair::SETTING_BATHROOM_SWITCH_ON_DELAY, 16)); // P21 is 0..15.
    CHECK(!component.set_time_delay(comfoair::SETTING_RF_HIGH_TIME_SHORT, 0));        // P25 is 1..20.
    CHECK(!component.set_time_delay(comfoair::SETTING_TIME_DELAY_COUNT, 1));
    CHECK(uart.output.empty());
  }

  {
    // Installer options and selects: read-modify-write of the status block.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    auto decode = make_decoder(component);
    comfoair::ComfoAirOptionSwitch fireplace, bypass;
    comfoair::ComfoAirSettingSelect type, priority;
    type.traits.set_options({"Left", "Right"});
    priority.traits.set_options({"Analog inputs", "Weekly program"});
    component.set_fireplace_installed(&fireplace);
    component.set_bypass_installed(&bypass);
    component.set_type_select(&type);
    component.set_priority_select(&priority);
    fireplace.turn_on();
    CHECK(uart.output.empty()); // No baseline yet.
    decode(RES_GET_STATUS, {0, 1, 2, 2, 0x02, 0, 0xFF, 0x03, 0x7F, 0, 0});
    CHECK(bypass.state && !fireplace.state);
    CHECK(type.active_index().value_or(9) == 1);
    fireplace.turn_on();
    CHECK(uart.output == expected_frame(CMD_SET_STATUS, {0, 1, 2, 2, 0x03, 0, 0, 0}));
    CHECK(fireplace.state);
    uart.output.clear();
    bypass.turn_off();
    CHECK(uart.output == expected_frame(CMD_SET_STATUS, {0, 0, 2, 2, 0x03, 0, 0, 0}));
    uart.output.clear();
    type.make_call().set_option("Left").perform();
    CHECK(uart.output == expected_frame(CMD_SET_STATUS, {0, 0, 1, 2, 0x03, 0, 0, 0}));
    uart.output.clear();

    // Priority (P58) lives in the analog block, written as a whole.
    priority.make_call().set_option("Weekly program").perform();
    CHECK(uart.output.empty()); // No baseline yet.
    decode(RES_GET_ANALOG_VALUES, {0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0});
    CHECK(priority.active_index().value_or(9) == 0);
    priority.make_call().set_option("Weekly program").perform();
    CHECK(uart.output ==
          expected_frame(CMD_SET_ANALOG_VALUES, {0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 1}));
  }

  {
    // Fault history, versions, actions and comfort temperature.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    component.setup();
    auto decode = make_decoder(component);
    text_sensor::TextSensor last, second, third, firmware, connector;
    component.set_last_error(&last);
    component.set_second_last_error(&second);
    component.set_third_last_error(&third);
    component.set_firmware_version(&firmware);
    component.set_connector_board_version(&connector);
    decode(RES_GET_FAULTS, {0, 0, 0x01, 0, 0, 0x02, 0, 0, 0, 0, 0, 0x01, 0, 0, 0x80, 0, 0x01});
    CHECK(last.state == "A1, A0");
    CHECK(second.state == "E2, EA1");
    CHECK(third.state == "A9");
    decode(RES_GET_FAULTS, {0, 0, 0, 0, 0, 0, 0, 0, 0}); // Short reply without EA and high A.
    CHECK(last.state == "None" && second.state == "None" && third.state == "None");
    decode(RES_GET_FIRMWARE_VERSION, {3, 10, 5, 'C', 'A', '1', '6', '0', ' ', ' ', ' ', ' ', ' '});
    CHECK(firmware.state == "CA160 v3.10 b5");
    decode(RES_GET_CONNECTOR_BOARD_VERSION, {1, 2, 'C', 'O', 'N', 'N', 0, 0, 0, 0, 0, 0, 0x21, 0});
    CHECK(connector.state == "CONN v1.02");
    // Real CA160 reply: the name field ends in a lone "v".
    decode(RES_GET_CONNECTOR_BOARD_VERSION, {0, 6, 'C', 'B', 'C', ' ', ' ', ' ', ' ', ' ', ' ', 'v', 0, 0});
    CHECK(connector.state == "CBC v0.06");
    decode(RES_GET_FIRMWARE_VERSION, {1, 40, 32, 'C', 'A', '1', '6', '0', ' ', ' ', ' ', ' ', ' '});
    CHECK(firmware.state == "CA160 v1.40 b32");

    comfoair::ComfoAirActionButton self_test, settings_reset;
    component.set_self_test(&self_test);
    component.set_settings_reset(&settings_reset);
    self_test.press();
    CHECK(uart.output == expected_frame(CMD_RESET_AND_SELF_TEST, {0, 0, 1, 0}));
    uart.output.clear();
    settings_reset.press();
    CHECK(uart.output == expected_frame(CMD_RESET_AND_SELF_TEST, {0, 1, 0, 0}));
    uart.output.clear();

    comfoair::ComfoAirSettingNumber comfort;
    comfort.traits.set_min_value(12);
    comfort.traits.set_max_value(28);
    comfort.traits.set_step(0.5);
    component.set_comfort_temperature_number(&comfort);
    decode(RES_GET_TEMPERATURES, {84, 48, 82, 84, 55, 0x0F, 0, 0, 0});
    CHECK(comfort.state == 22);
    comfort.make_call().set_value(22.5).perform();
    CHECK(uart.output == expected_frame(CMD_SET_COMFORT_TEMPERATURE, {85}));
  }

  {
    // Efficiency: exhaust and supply side, unknown while bypass or frost
    // protection distort it or indoor and outdoor are too close.
    TestUART uart;
    TestComfoAir component;
    component.set_uart_parent(&uart);
    auto decode = make_decoder(component);
    sensor::Sensor exhaust_side, supply_side;
    component.set_heat_recovery_efficiency(&exhaust_side);
    component.set_supply_air_efficiency(&supply_side);
    component.update_counter_ = 1;
    component.update(); // The efficiency needs the bypass state.
    CHECK(uart.output == std::vector<uint8_t>({7, 0xF0, 0, CMD_GET_VALVE_STATUS, 0, 0xBA, 7, 0x0F}));
    // Outside 4, supply 21, return 22, exhaust 7.5 degrees.
    const std::initializer_list<uint8_t> winter = {84, 48, 82, 84, 55, 0x0F, 0, 0, 0};
    decode(RES_GET_TEMPERATURES, winter);
    CHECK(std::isnan(exhaust_side.state) && std::isnan(supply_side.state)); // Bypass and frost unknown.
    decode(RES_GET_VALVE_STATUS, {0, 2, 0, 0});
    decode(RES_GET_PREHEATING_STATUS, {0, 0, 2, 0, 0, 2});
    decode(RES_GET_TEMPERATURES, winter);
    CHECK(std::fabs(exhaust_side.state - 80.5556f) < 0.01f);
    CHECK(std::fabs(supply_side.state - 94.4444f) < 0.01f);
    decode(RES_GET_VALVE_STATUS, {100, 2, 0, 0});
    decode(RES_GET_TEMPERATURES, winter);
    CHECK(std::isnan(exhaust_side.state) && std::isnan(supply_side.state));
    decode(RES_GET_VALVE_STATUS, {0, 2, 0, 0});
    decode(RES_GET_PREHEATING_STATUS, {0, 1, 2, 0, 0, 2});
    decode(RES_GET_TEMPERATURES, winter);
    CHECK(std::isnan(exhaust_side.state));
    decode(RES_GET_PREHEATING_STATUS, {0, 0, 2, 0, 0, 2});
    decode(RES_GET_TEMPERATURES, {84, 76, 82, 84, 80, 0x0F, 0, 0, 0}); // Outside 18: 4 K is too close.
    CHECK(std::isnan(exhaust_side.state));
    component.set_efficiency_min_temperature_difference(3.0f);
    decode(RES_GET_TEMPERATURES, {84, 76, 82, 84, 80, 0x0F, 0, 0, 0});
    CHECK(std::fabs(exhaust_side.state - 50.0f) < 0.01f);
    decode(RES_GET_TEMPERATURES, {84, 76, 82, 84, 80, 0x07, 0, 0, 0}); // No T4 sensor.
    CHECK(std::isnan(exhaust_side.state) && !std::isnan(supply_side.state));
  }
}

inline void run_protocol_tests()
{
  using namespace esphome::comfoair;
  TestUART uart;
  TestComfoAir component;
  component.set_uart_parent(&uart);
  struct
  {
    uint8_t before{0xA5};
    uint8_t data[MAX_MESSAGE_SIZE]{};
    uint8_t after{0x5A};
  } guarded;
  uint8_t *buffer = guarded.data;
  uint8_t index = 0;
  auto feed = [&](const std::vector<uint8_t> &bytes)
  {
    rx_status status = RX_STATUS_DEFAULT;
    for (uint8_t byte : bytes)
    {
      status = component.checkRx_(buffer, &index, byte);
      CHECK(index < MAX_MESSAGE_SIZE);
      CHECK(guarded.before == 0xA5 && guarded.after == 0x5A);
    }
    return status;
  };

  uint8_t message[] = {0, 0x10, 1, 0x07};
  CHECK(component.calcChecksum_(message) == 0xC5);
  component.write_command_(0x10, message + 3, 1);
  const std::vector<uint8_t> frame = {7, 0xF0, 0, 0x10, 1, 7, 7, 0xC5, 7, 0x0F};
  CHECK(uart.output == frame);
  CHECK(feed(frame) == RX_STATUS_RECEIVED_MESSAGE);
  CHECK(buffer[3] == 7);

  // 07 07 0F inside the payload is an escaped 07 followed by data, not STOP.
  CHECK(feed({7, 0xF0, 0, 0x10, 4, 7, 7, 0x0F, 80, 81, 0x78, 7, 0x0F}) == RX_STATUS_RECEIVED_MESSAGE);
  CHECK(buffer[3] == 7 && buffer[4] == 0x0F && buffer[6] == 81);
  // Exercise all bytes following an escaped prefix, including START and ACK.
  for (unsigned suffix = 0; suffix <= 255; suffix++)
  {
    const uint8_t data[] = {7, uint8_t(suffix), 7, 7};
    uart.output.clear();
    component.write_command_(0x10, data, sizeof(data));
    CHECK(feed(uart.output) == RX_STATUS_RECEIVED_MESSAGE);
    CHECK(std::equal(data, data + sizeof(data), buffer + 3));
  }

  auto corrupt = frame;
  corrupt[7] ^= 1;
  CHECK(feed(corrupt) == RX_STATUS_RECEIVED_INVALID_MESSAGE);
  CHECK(index == 0);
  CHECK(feed({7, 0xF0, 0, 0x10}) != RX_STATUS_RECEIVED_MESSAGE);
  CHECK(feed(frame) == RX_STATUS_RECEIVED_MESSAGE);
  auto wrong_length = frame;
  wrong_length[4] = 2;
  CHECK(feed(wrong_length) == RX_STATUS_RECEIVED_INVALID_MESSAGE);

  // Checksum 0x07 is accepted both escaped and raw.
  uart.output.clear();
  component.write_command_(0x5A, nullptr, 0);
  CHECK(uart.output == std::vector<uint8_t>({7, 0xF0, 0, 0x5A, 0, 7, 7, 7, 0x0F}));
  CHECK(feed(uart.output) == RX_STATUS_RECEIVED_MESSAGE);
  CHECK(feed({7, 0xF0, 0, 0x5A, 0, 7, 7, 0x0F}) == RX_STATUS_RECEIVED_MESSAGE);

  // Worst case: all payload bytes and the checksum need escaping.
  std::vector<uint8_t> payload(MAX_PROTOCOL_DATA_SIZE, 7);
  uart.output.clear();
  component.write_command_(0x6A, payload.data(), payload.size());
  CHECK(uart.output.size() == 69);
  CHECK(uart.output.size() <= MAX_MESSAGE_SIZE);
  CHECK(feed(uart.output) == RX_STATUS_RECEIVED_MESSAGE);
  CHECK(buffer[2] == MAX_PROTOCOL_DATA_SIZE);
  uart.output.clear();
  payload.push_back(7);
  component.write_command_(0x10, payload.data(), payload.size());
  CHECK(uart.output.empty());
  CHECK(feed({7, 0xF0, 0, 0x10, uint8_t(MAX_PROTOCOL_DATA_SIZE + 1)}) == RX_STATUS_RECEIVED_INVALID_MESSAGE);
  CHECK(index == 0);
  // Repeated wraps must stay in bounds and allow the next frame to resynchronize.
  feed(std::vector<uint8_t>(MAX_MESSAGE_SIZE * 4, 0x55));
  CHECK(feed(frame) == RX_STATUS_RECEIVED_MESSAGE);
  CHECK(feed({7, 0xF3}) == RX_STATUS_RECEIVED_ACK);
  CHECK(feed({0x55, 7, 0xF3}) == RX_STATUS_RECEIVED_ACK);
  CHECK(index == 0);

  // Exercise the real loop: only valid messages get an ACK; ACKs are not echoed.
  for (const auto &bytes : {frame, corrupt, std::vector<uint8_t>{7, 0xF3}, std::vector<uint8_t>{7, 0xF0, 0, 0x10}})
  {
    uart.output.clear();
    uart.input.assign(bytes.begin(), bytes.end());
    component.loop();
    if (bytes == frame)
      CHECK(uart.output == std::vector<uint8_t>({7, 0xF3}));
    else
      CHECK(uart.output.empty());
  }
  run_decoder_tests();
  run_proxy_tests();
  run_control_tests();
  run_extension_tests();
  std::puts("ComfoAir protocol and decoder tests passed");
}

#undef CHECK

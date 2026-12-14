#pragma once

#include "esphome.h"
#include "esphome/components/button/button.h"
#include "esphome/components/climate/climate.h"
#include "esphome/components/climate/climate_mode.h"
#include "esphome/components/climate/climate_traits.h"
#include "esphome/components/number/number.h"
#include "esphome/components/select/select.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/uart/uart.h"
#include "esphome/core/component.h"
#include "registers.h"

#include <algorithm>
#include <cmath>

namespace esphome
{
namespace comfoair
{

// These are the possible status of the two receive functions for CA and CS
typedef enum
{
  RX_STATUS_DEFAULT,                   // default (should not happen. coding error?)
  RX_STATUS_RECEIVED_ACK,              // ACK received
  RX_STATUS_RECEIVED_MESSAGE,          // message received
  RX_STATUS_RECEIVED_INVALID_MESSAGE,  // invalid message received (rx error)
  RX_STATUS_RECEIVED_START_OF_MESSAGE, // found rx-Start and adjusted buffer accordingly (just 4 info. no error.)
  RX_STATUS_WRAPPED_BUFFER_INDEX       // wrapped buffer index (just 4 info. no error.)
} rx_status;

static const uint8_t COMFOAIR_MIN_SUPPORTED_TEMP = 12;
static const uint8_t COMFOAIR_MAX_SUPPORTED_TEMP = 29;
static const float COMFOAIR_SUPPORTED_TEMP_STEP = 0.5f;
static const uint8_t MAX_MESSAGE_SIZE = 70U;
// Reserve enough room for start/stop markers, command, length, and a
// worst-case escaped checksum in addition to a fully escaped payload.
static const uint8_t MAX_PROTOCOL_DATA_SIZE = (MAX_MESSAGE_SIZE - 9U) / 2U;

static const char *TAG = "comfoair";

// Settings behind ComfoAirSettingNumber. 0..7 are the bytes of the time delay
// reply (0xCA) and write (0xCB), in that order.
enum ComfoAirNumberSetting : uint8_t
{
  SETTING_BATHROOM_SWITCH_ON_DELAY = 0,        // P21
  SETTING_BATHROOM_SWITCH_OFF_DELAY = 1,       // P22
  SETTING_L1_SWITCH_OFF_DELAY = 2,             // P23
  SETTING_BOOST_VENTILATION_TIME = 3,          // P27
  SETTING_FILTER_WARNING_INTERVAL = 4,         // P24
  SETTING_RF_HIGH_TIME_SHORT = 5,              // P25
  SETTING_RF_HIGH_TIME_LONG = 6,               // P26
  SETTING_EXTRACTOR_HOOD_SWITCH_OFF_DELAY = 7, // P20
  SETTING_TIME_DELAY_COUNT = 8,
  SETTING_COMFORT_TEMPERATURE = 16, // P41
};

// Limits of the time delay bytes, from the ComfoAir installer manual.
static const uint8_t TIME_DELAY_MIN[SETTING_TIME_DELAY_COUNT] = {0, 0, 0, 0, 10, 1, 1, 0};
static const uint8_t TIME_DELAY_MAX[SETTING_TIME_DELAY_COUNT] = {15, 120, 120, 120, 26, 20, 120, 120};

// Selects behind ComfoAirSettingSelect.
enum ComfoAirSelectSetting : uint8_t
{
  SELECT_UNIT_TYPE = 0,       // status byte 2: 1 = left, 2 = right
  SELECT_ENTHALPY = 1,        // status byte 6: 0 = absent, 1 = present, 2 = without sensor (P59)
  SELECT_EWT = 2,             // status byte 7: 0 = absent, 1 = regulated, 2 = unregulated
  SELECT_ANALOG_PRIORITY = 3, // analog byte 18: 0 = analog inputs, 1 = weekly program (P58)
  SELECT_SETTING_COUNT = 4,
};

// Installed options behind ComfoAirOptionSwitch (status bytes of 0xD6 / 0xD7).
enum ComfoAirOptionSetting : uint8_t
{
  OPTION_PREHEATING = 0,      // byte 0 (P51)
  OPTION_BYPASS = 1,          // byte 1
  OPTION_FIREPLACE = 2,       // byte 4 bit 0x01 (P50)
  OPTION_KITCHEN_HOOD = 3,    // byte 4 bit 0x02
  OPTION_POSTHEATING = 4,     // byte 4 bit 0x04
  OPTION_POSTHEATING_PWM = 5, // byte 4 bit 0x40
  OPTION_SETTING_COUNT = 6,
};

// Command 0xDB bytes behind ComfoAirActionButton.
enum ComfoAirAction : uint8_t
{
  ACTION_RESET_ERRORS = 0,
  ACTION_RESET_SETTINGS = 1,
  ACTION_SELF_TEST = 2,
  ACTION_RESET_FILTER = 3,
};

// Fan level limits per level (absent, low, medium, high), from the installer
// manual (P30..P37). Absent also accepts 0, which stops that fan.
static const uint8_t FAN_LEVEL_MIN[4] = {15, 16, 17, 18};
static const uint8_t FAN_LEVEL_MAX[4] = {97, 98, 99, 100};

class ComfoAirComponent;

class ComfoAirSizeSelect : public select::Select
{
public:
  void set_parent(ComfoAirComponent *parent) { this->parent_ = parent; }

protected:
  // SelectCall validates the option and passes its index. The string overload
  // stays Select's own, which maps a valid option to this index overload.
  using select::Select::control;
  void control(size_t index) override;

private:
  ComfoAirComponent *parent_{nullptr};
};

class ComfoAirNumber : public number::Number
{
public:
  void set_parent(ComfoAirComponent *parent) { this->parent_ = parent; }

protected:
  void control(float value) override;

private:
  ComfoAirComponent *parent_{nullptr};
};

class ComfoAirSyncButton : public button::Button
{
public:
  void set_parent(ComfoAirComponent *parent) { this->parent_ = parent; }

protected:
  void press_action() override;

private:
  ComfoAirComponent *parent_{nullptr};
};

class ComfoAirFilterResetButton : public button::Button
{
public:
  void set_parent(ComfoAirComponent *parent) { this->parent_ = parent; }

protected:
  void press_action() override;

private:
  ComfoAirComponent *parent_{nullptr};
};

class ComfoAirErrorResetButton : public button::Button
{
public:
  void set_parent(ComfoAirComponent *parent) { this->parent_ = parent; }

protected:
  void press_action() override;

private:
  ComfoAirComponent *parent_{nullptr};
};

// A setting the unit reports and accepts as part of a larger block
// (time delays, comfort temperature).
class ComfoAirSettingNumber : public number::Number
{
public:
  void set_parent(ComfoAirComponent *parent) { this->parent_ = parent; }
  void set_setting(uint8_t setting) { this->setting_ = setting; }
  uint8_t get_setting() const { return this->setting_; }

protected:
  void control(float value) override;

private:
  ComfoAirComponent *parent_{nullptr};
  uint8_t setting_{0};
};

// An installer option (status reply 0xD6, written with 0xD7).
class ComfoAirOptionSwitch : public switch_::Switch
{
public:
  void set_parent(ComfoAirComponent *parent) { this->parent_ = parent; }
  void set_option(uint8_t option) { this->option_ = option; }
  uint8_t get_option() const { return this->option_; }

protected:
  void write_state(bool state) override;

private:
  ComfoAirComponent *parent_{nullptr};
  uint8_t option_{0};
};

// A multiple-choice installer setting (unit type, enthalpy, EWT, priority).
class ComfoAirSettingSelect : public select::Select
{
public:
  void set_parent(ComfoAirComponent *parent) { this->parent_ = parent; }
  void set_setting(uint8_t setting) { this->setting_ = setting; }
  uint8_t get_setting() const { return this->setting_; }

protected:
  using select::Select::control;
  void control(size_t index) override;

private:
  ComfoAirComponent *parent_{nullptr};
  uint8_t setting_{0};
};

// Self-test and settings reset (command 0xDB).
class ComfoAirActionButton : public button::Button
{
public:
  void set_parent(ComfoAirComponent *parent) { this->parent_ = parent; }
  void set_action(uint8_t action) { this->action_ = action; }

protected:
  void press_action() override;

private:
  ComfoAirComponent *parent_{nullptr};
  uint8_t action_{0};
};

class ComfoAirComponent : public climate::Climate, public PollingComponent, public uart::UARTDevice
{
  friend class ComfoAirSizeSelect;
  friend class ComfoAirNumber;
  friend class ComfoAirSyncButton;
  friend class ComfoAirFilterResetButton;
  friend class ComfoAirErrorResetButton;
  friend class ComfoAirSettingNumber;
  friend class ComfoAirOptionSwitch;
  friend class ComfoAirSettingSelect;
  friend class ComfoAirActionButton;

public:
  // Poll every 2000ms (previously 600ms)
  ComfoAirComponent() : Climate(), PollingComponent(2000), UARTDevice() {}

  void setup() override
  {
    this->started_at_ = millis();
    // Fan only is the sole supported mode; never publish the default (Off).
    this->mode = climate::CLIMATE_MODE_FAN_ONLY;
    // Climate leaves the target uninitialised. The ventilation-level reply
    // publishes the climate before the first temperature reply, so start unknown.
    this->target_temperature = NAN;
  }

  // Return the traits of this controller.
  climate::ClimateTraits traits() override
  {
    auto traits = climate::ClimateTraits();
    traits.add_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE);
    if (this->climate_off_mode_)
      traits.set_supported_modes({climate::CLIMATE_MODE_OFF, climate::CLIMATE_MODE_FAN_ONLY});
    else
      traits.set_supported_modes({climate::CLIMATE_MODE_FAN_ONLY});
    traits.clear_feature_flags(climate::CLIMATE_REQUIRES_TWO_POINT_TARGET_TEMPERATURE);
    traits.clear_feature_flags(climate::CLIMATE_SUPPORTS_ACTION);
    traits.set_visual_min_temperature(COMFOAIR_MIN_SUPPORTED_TEMP);
    traits.set_visual_max_temperature(COMFOAIR_MAX_SUPPORTED_TEMP);
    traits.set_visual_temperature_step(COMFOAIR_SUPPORTED_TEMP_STEP);
    traits.set_supported_fan_modes({
        climate::CLIMATE_FAN_LOW,
        climate::CLIMATE_FAN_MEDIUM,
        climate::CLIMATE_FAN_HIGH,
    });
    // Units without sensors at the analog inputs run Absent after Auto.
    if (this->climate_auto_fan_mode_)
      traits.add_supported_fan_mode(climate::CLIMATE_FAN_AUTO);
    // Absent under its own name instead of Quiet (registered in set_absent_fan_mode_name).
    if (this->absent_fan_mode_name_ == nullptr)
      traits.add_supported_fan_mode(climate::CLIMATE_FAN_QUIET);
    return traits;
  }

  // Override control to change settings of the climate device.
  void control(const climate::ClimateCall &call) override
  {
    if (this->climate_off_mode_ && call.get_mode().has_value())
    {
      if (*call.get_mode() == climate::CLIMATE_MODE_OFF)
      {
        // Off: stop both fans at the absent level by setting it to 0 %.
        if (this->set_absent_levels_(0, 0))
          this->set_level_(0x01);
      }
      else if (*call.get_mode() == climate::CLIMATE_MODE_FAN_ONLY)
      {
        this->restore_absent_levels_();
      }
    }
    if (call.has_custom_fan_mode() && this->absent_fan_mode_name_ != nullptr &&
        call.get_custom_fan_mode() == this->absent_fan_mode_name_)
    {
      this->restore_absent_levels_();
      this->set_level_(0x01);
    }
    else if (call.get_fan_mode().has_value())
    {
      int level;

      switch (*call.get_fan_mode())
      {
      case climate::CLIMATE_FAN_HIGH:
        level = 0x04;
        break;
      case climate::CLIMATE_FAN_MEDIUM:
        level = 0x03;
        break;
      case climate::CLIMATE_FAN_LOW:
        level = 0x02;
        break;
      // Absent: fans keep running at the absent percentages, so it is reported
      // as Quiet. Off is still accepted from lambdas written for older versions.
      case climate::CLIMATE_FAN_QUIET:
      case climate::CLIMATE_FAN_OFF:
        level = 0x01;
        break;
      case climate::CLIMATE_FAN_AUTO:
        level = this->climate_auto_fan_mode_ ? 0x00 : -1;
        break;
      case climate::CLIMATE_FAN_ON:
      case climate::CLIMATE_FAN_MIDDLE:
      case climate::CLIMATE_FAN_DIFFUSE:
      default:
        level = -1;
        break;
      }

      if (level >= 0)
      {
        // Any fan mode leaves Off: the absent level runs again.
        this->restore_absent_levels_();
        set_level_(level);
      }
    }
    if (call.get_target_temperature().has_value())
    {
      set_comfort_temperature_(*call.get_target_temperature());
    }
  }

  void dump_config() override
  {
    ESP_LOGCONFIG(TAG, "ComfoAir:");
    ESP_LOGCONFIG(TAG, "  Component version: 1.1.0");
    ESP_LOGCONFIG(TAG, "  Communication timeout: %u ms", static_cast<unsigned>(this->communication_timeout_));
    // LOG_UPDATE_INTERVAL(this);
    // At boot this runs before the unit has answered the version requests;
    // each version is also logged when it arrives.
    if (!this->bootloader_version_received_ && !this->firmware_version_received_ &&
        !this->connector_board_version_received_)
    {
      ESP_LOGCONFIG(TAG, "  Unit versions: not received yet");
    }
    if (this->bootloader_version_received_)
      this->log_bootloader_version_();
    if (this->firmware_version_received_)
      this->log_firmware_version_();
    if (this->connector_board_version_received_)
      this->log_connector_board_version_();
    if (this->has_proxy_uart_)
    {
      ESP_LOGCONFIG(TAG, "  Display proxy UART: enabled (CCEase / ComfoSense)");
    }
  }

  void update() override
  {
    // Do not start ESP polls while the display owns the unit bus or has a
    // command waiting, or while queued control commands wait for the bus.
    if (this->has_proxy_uart_ &&
        (this->proxy_msg_pending_ || this->bus_owner_ != BusOwner::IDLE || this->queued_command_count_ != 0))
    {
      return;
    }
    if (this->in_display_quiet_window_())
    {
      return;
    }
    // Without a proxy, a poll also waits for the pause after a control command.
    if (this->in_control_gap_() || (!this->has_proxy_uart_ && this->queued_command_count_ != 0))
    {
      return;
    }
    // A wall panel on the same line polls every 200 ms: wait for its pause
    // (loop() runs the update then).
    if (!this->send_window_open_())
    {
      this->update_deferred_ = true;
      return;
    }
    this->update_deferred_ = false;

    // Confirm writes using device responses, including rejected or expired writes.
    if (this->refresh_status_)
    {
      if (write_command_(CMD_GET_STATUS, nullptr, 0))
        this->refresh_status_ = false;
      return;
    }
    if (this->refresh_level_)
    {
      if (write_command_(CMD_GET_VENTILATION_LEVEL, nullptr, 0))
      {
        this->refresh_level_ = false;
        this->level_reply_wanted_ = true;
        this->level_repolls_ = LEVEL_REPOLLS;
        this->level_polled_at_ = millis();
      }
      return;
    }
    // A write is confirmed by the level reply. Ask again every second while a
    // level or fan level write waits for its confirmation: a reply that came
    // too early to be checked would otherwise leave it to the next poll cycle,
    // up to 20 s later. Without a pending check, an unanswered readback is
    // asked again at most LEVEL_REPOLLS times.
    if (this->level_reply_wanted_ && this->level_repolls_ == 0 && !this->confirmation_pending_())
      this->level_reply_wanted_ = false;
    if ((this->level_reply_wanted_ || this->confirmation_pending_()) &&
        (millis() - this->level_polled_at_) >= LEVEL_REPOLL_MS)
    {
      if (write_command_(CMD_GET_VENTILATION_LEVEL, nullptr, 0))
      {
        if (this->level_reply_wanted_)
        {
          ESP_LOGD(TAG, "No level reply yet, asking again");
          if (this->level_repolls_ != 0)
            this->level_repolls_--;
        }
        else
        {
          ESP_LOGV(TAG, "Asking for the level to confirm a write");
        }
        this->level_polled_at_ = millis();
        return;
      }
    }
    if (this->refresh_temperatures_)
    {
      if (write_command_(CMD_GET_TEMPERATURES, nullptr, 0))
        this->refresh_temperatures_ = false;
      return;
    }
    // Temperatures come every TEMPERATURE_POLL_MS between the cycle's slots:
    // the unit reports 0.5 degree steps, and more samples make the sensors'
    // moving average finer. The first poll comes from the cycle's slot 4.
    if (this->temperatures_polled_at_ != 0 &&
        (millis() - this->temperatures_polled_at_) >= TEMPERATURE_POLL_MS)
    {
      if (write_command_(CMD_GET_TEMPERATURES, nullptr, 0))
        this->temperatures_polled_at_ = millis() | 1;
      return;
    }
    if (this->refresh_time_delay_)
    {
      if (write_command_(CMD_GET_TIME_DELAY, nullptr, 0))
        this->refresh_time_delay_ = false;
      return;
    }
    if (this->refresh_analog_)
    {
      if (write_command_(CMD_GET_ANALOG_VALUES, nullptr, 0))
        this->refresh_analog_ = false;
      return;
    }
    if (this->refresh_faults_)
    {
      if (write_command_(CMD_GET_FAULTS, nullptr, 0))
        this->refresh_faults_ = false;
      return;
    }

    ESP_LOGD(TAG, "Component update: %d", update_counter_);
    // A slot without configured entities sends nothing and must still advance.
    // Only a send that fails in this update keeps the slot for the next update.
    this->last_command_sent_ = true;
    switch (update_counter_)
    {
    case -4:
      write_command_(CMD_GET_BOOTLOADER_VERSION, nullptr, 0);
      break;
    case -3:
      write_command_(CMD_GET_FIRMWARE_VERSION, nullptr, 0);
      break;
    case -2:
      write_command_(CMD_GET_CONNECTOR_BOARD_VERSION, nullptr, 0);
      break;
    case -1:
      write_command_(CMD_GET_STATUS, nullptr, 0);
      break;
    case 0:
      get_fan_status_();
      break;
    case 1:
      get_valve_status_();
      break;
    case 2:
      get_sensor_data_();
      break;
    case 3:
      get_ventilation_level_();
      break;
    case 4:
      get_temperatures_();
      break;
    case 5:
      get_error_status_();
      break;
    case 6:
      get_bypass_control_status_();
      break;
    case 7:
      get_operation_hours_();
      break;
    case 8:
      get_preheating_status_();
      break;
    case 9:
      get_time_delay_();
      break;
    case 10:
      get_inputs_();
      break;
    case 11:
      get_analog_values_();
      break;
    default:
      ESP_LOGI(TAG, "Component update: %d", update_counter_);
      break;
    }

    if (!this->last_command_sent_)
    {
      return;
    }

    update_counter_++;
    if (update_counter_ > 11) // num_update_counter_elements_
    {
      update_counter_ = 0;
    }
  }

  void loop() override
  {
    this->check_communication_();
    /*
    TX:
    1. Build TX-array:
      - 2 Byte Command
      - 1 Byte Size = amount of data bytes (0...n)
      - 0...n data bytes = payload data (without doubled 0x07 bytes yet)
    2. Calculate and append checksum across TX-array.
    3. transmit function:
      - transmit 2 Byte "START" (0x07 0xF0)
      - transmit TX-array
        - transmit byte 1 to byte 3
        - transmit byte 4 to byte [3.byte + 3] while transmitting each 0x07 twice.
        - transmit byte [3.byte + 4].
      - transmit 2 Byte "STOP" (0x07 0x0F)

    RX:
    1. read uart byte by byte into RX-array
      - search for ACK (0x07 0xF3) -> announce new ACK
      - search for START (0x07 0xF0) and STOP (0x07 0x0F) -> announce new message
    2. remove START, STOP and doubled 0x07 from new RX-array to get clean data.
    3. calculate and verify checksum of new message.
      - send ACK?
    4. process RX data
    */

    if (this->has_proxy_uart_)
    {
      // A partial unit frame blocks the bus (see try_acquire_bus_), so drop it
      // when the transaction times out or when the unit stops sending mid-frame.
      if (this->bus_owner_ != BusOwner::IDLE && (millis() - this->bus_busy_since_) > BUS_TRANSACTION_TIMEOUT_MS)
      {
        ESP_LOGW(TAG, "Unit bus transaction timeout (owner=%u), releasing", static_cast<unsigned>(this->bus_owner_));
        this->caRxIdx_u8 = 0;
        this->release_bus_();
      }
      else if (this->bus_owner_ == BusOwner::IDLE && this->caRxIdx_u8 != 0 &&
               (millis() - this->last_unit_rx_) > BUS_TRANSACTION_TIMEOUT_MS)
      {
        ESP_LOGW(TAG, "Dropping incomplete unit frame (%u bytes)", this->caRxIdx_u8);
        this->caRxIdx_u8 = 0;
      }
      this->flush_pending_proxy_command_();
      this->flush_queued_commands_();
      this->service_rx_(this->uart_proxy_, this->proxy_rx_buffer_, &this->proxy_rx_idx_, true);
    }
    else if (!this->in_control_gap_())
    {
      this->flush_queued_commands_();
    }
    if (!this->has_proxy_uart_ && this->expected_reply_ != 0 &&
        (millis() - this->last_write_at_) >= BUS_TRANSACTION_TIMEOUT_MS)
    {
      ESP_LOGD(TAG, "No reply 0x%02X from the unit within %u ms", this->expected_reply_,
               static_cast<unsigned>(BUS_TRANSACTION_TIMEOUT_MS));
      this->expected_reply_ = 0;
    }
    this->release_held_level_();
    if (this->update_deferred_ && this->send_window_open_())
      this->update();

    this->service_rx_(*this, this->caRxBuffer_au8, &this->caRxIdx_u8, false);
  }

  float get_setup_priority() const override { return setup_priority::DATA; }

  void log_bootloader_version_()
  {
    const uint8_t *p = this->bootloader_version_;
    ESP_LOGCONFIG(TAG, "  Bootloader %.10s v%0d.%02d b%2d", p + 3, p[0], p[1], p[2]);
  }

  void log_firmware_version_()
  {
    const uint8_t *p = this->firmware_version_;
    ESP_LOGCONFIG(TAG, "  Firmware %.10s v%0d.%02d b%2d", p + 3, p[0], p[1], p[2]);
  }

  void log_connector_board_version_()
  {
    const uint8_t *p = this->connector_board_version_;
    ESP_LOGCONFIG(TAG, "  Connector Board %.10s v%0d.%02d", p + 2, p[0], p[1]);
    // Braces: with a log level below CONFIG the macro is empty.
    if (p[12] != 0)
    {
      ESP_LOGCONFIG(TAG, "  CC-Ease v%0d.%02d", p[12] >> 4, p[12] & 0x0f);
    }
    if (p[13] != 0)
    {
      ESP_LOGCONFIG(TAG, "  CC-Luxe v%0d.%02d", p[13] >> 4, p[13] & 0x0f);
    }
  }

  void reset_errors(void) { reset_errors_(false, true); }

  void reset_filters(void) { reset_errors_(true, false); }

  // Backward-compatible names used by existing YAML configurations.
  void error_reset(void) { reset_errors(); }
  void filter_reset(void) { reset_filters(); }

  void set_uart_component(uart::UARTComponent *parent) { set_uart_parent(parent); }
  void set_proxy_uart_component(uart::UARTComponent *proxy)
  {
    this->uart_proxy_.set_uart_parent(proxy);
    this->has_proxy_uart_ = true;
  }
  bool set_unit_size(uint8_t raw_size);
  void set_size_select(ComfoAirSizeSelect *size_select);

  void set_level(int level) { set_level_(level); }
  // Set the unit's RS232 mode (command 0x9B): 0 = end, 1 = PC only,
  // 3 = PC master, 4 = PC log mode. For tests beside a wall panel.
  bool set_rs232_mode(uint8_t mode)
  {
    if (mode != 0 && mode != 1 && mode != 3 && mode != 4)
    {
      ESP_LOGW(TAG, "Ignoring invalid RS232 mode %u", mode);
      return false;
    }
    ESP_LOGI(TAG, "Setting RS232 mode to %u", mode);
    uint8_t command[1] = {mode};
    return send_control_command_(CMD_SET_RS232_MODE, command, sizeof(command));
  }
  // RS232 mode from the unit's last reply 0x9C (-1: none seen): 0 = without
  // connection, 1 = PC only, 2 = CC Ease only, 3 = PC master, 4 = PC log mode.
  int rs232_mode() const { return this->rs232_mode_; }
  void set_comfort_temperature(float temperature) { set_comfort_temperature_(temperature); }
  void set_communication_timeout(uint32_t timeout) { this->communication_timeout_ = timeout; }
  void set_climate_use_supply_air(bool value) { this->climate_use_supply_air_ = value; }
  // Report Absent as a custom fan mode with this name instead of Quiet.
  void set_absent_fan_mode_name(const char *name)
  {
    this->absent_fan_mode_name_ = name;
    this->set_supported_custom_fan_modes({name});
  }
  // Offer climate mode Off: it sets both absent levels to 0 % and selects Absent.
  void set_climate_off_mode(bool value) { this->climate_off_mode_ = value; }
  // Offer fan mode Auto (level 0). Without sensors at the analog inputs a
  // ComfoAir 160 runs Absent after it, so Auto can be left out.
  void set_climate_auto_fan_mode(bool value) { this->climate_auto_fan_mode_ = value; }
  void set_connected(binary_sensor::BinarySensor *value) { this->connected = value; }
  void set_response_age(sensor::Sensor *value) { this->response_age = value; }
  void set_efficiency_min_temperature_difference(float value) { this->efficiency_min_delta_ = value; }

  // Start the unit's self-test (P76).
  void start_self_test() { this->run_action_(ACTION_SELF_TEST); }
  // Reset all settings to factory defaults (P75).
  void reset_settings() { this->run_action_(ACTION_RESET_SETTINGS); }
  // Set a time delay (see ComfoAirNumberSetting) in minutes, or weeks for the filter interval.
  bool set_time_delay(uint8_t index, float value) { return this->set_time_delay_(index, value); }
  // Set a fan level in %: side 0 = exhaust (return) air, 1 = supply air;
  // level 0 = absent, 1 = low, 2 = medium, 3 = high.
  bool set_fan_level(uint8_t side, uint8_t level, float value)
  {
    static const uint8_t indexes[2][4] = {{0, 1, 2, 6}, {3, 4, 5, 7}};
    if (side > 1 || level > 3)
      return false;
    return this->set_fan_level_byte_(indexes[side][level], value);
  }

protected:
  // --- setter ---

  void run_action_(uint8_t action)
  {
    if (action > ACTION_RESET_FILTER)
      return;
    uint8_t command[CMD_RESET_AND_SELF_TEST_LENGTH] = {0, 0, 0, 0};
    command[action] = 1;
    static const char *const names[] = {"error reset", "settings reset", "self-test", "filter reset"};
    ESP_LOGI(TAG, "Sending %s", names[action]);
    if (!send_control_command_(CMD_RESET_AND_SELF_TEST, command, sizeof(command)))
      return;
    if (action == ACTION_RESET_SETTINGS)
    {
      // Every setting may have changed; read them back.
      this->refresh_status_ = true;
      this->refresh_level_ = true;
      this->refresh_temperatures_ = true;
      this->refresh_time_delay_ = true;
      this->refresh_analog_ = this->analog_values_needed_();
    }
    this->refresh_faults_ = this->faults_needed_();
  }

  void reset_errors_(bool filters, bool errors)
  {
    uint8_t reset_cmd[CMD_RESET_AND_SELF_TEST_LENGTH] = {errors ? (uint8_t)1 : (uint8_t)0, 0, 0,
                                                         filters ? (uint8_t)1 : (uint8_t)0};
    send_control_command_(CMD_RESET_AND_SELF_TEST, reset_cmd, sizeof(reset_cmd));
  }

  void set_level_(int level)
  {
    if (level < 0 || level > 4)
    {
      ESP_LOGI(TAG, "Ignoring invalid level request: %i", level);
      return;
    }

    ESP_LOGI(TAG, "Setting level to: %i", level);
    // Without a proxy the unit dropped new fan levels when the level command
    // came right after them, so the level waits until they are confirmed.
    if (this->fan_levels_pending_())
    {
      ESP_LOGD(TAG, "Level %i waits for the fan levels to be confirmed", level);
      this->held_level_ = level;
      return;
    }
    this->held_level_ = -1;
    if (!this->send_level_command_(static_cast<uint8_t>(level)))
      return;
    // Auto is not checked: the unit then reports the level the panel chose.
    this->requested_level_ = level == 0 ? -1 : level;
    this->level_retries_ = LEVEL_RETRIES;
    this->level_written_at_ = millis();
  }

  // True while a fan level write without a proxy is queued or not confirmed.
  bool fan_levels_pending_()
  {
    if (this->has_proxy_uart_ || this->control_gap_ms_ == 0)
      return false;
    for (uint8_t i = 0; i < this->queued_command_count_; i++)
    {
      if (this->queued_commands_[i].command == CMD_SET_VENTILATION_LEVEL)
        return true;
    }
    return this->fan_levels_check_ && (millis() - this->fan_levels_written_at_) <= LEVEL_CONFIRM_TIMEOUT_MS;
  }

  // True while a level or fan level write waits for the unit to confirm it.
  bool confirmation_pending_()
  {
    const uint32_t now = millis();
    return (this->fan_levels_check_ && (now - this->fan_levels_written_at_) <= LEVEL_CONFIRM_TIMEOUT_MS) ||
           (this->requested_level_ >= 0 && (now - this->level_written_at_) <= LEVEL_CONFIRM_TIMEOUT_MS);
  }

  // Send a held level once the fan levels are confirmed or given up.
  void release_held_level_()
  {
    if (this->held_level_ < 0 || this->fan_levels_pending_())
      return;
    const int level = this->held_level_;
    this->held_level_ = -1;
    this->set_level_(level);
  }

  bool send_level_command_(uint8_t level)
  {
    uint8_t command[CMD_SET_LEVEL_LENGTH] = {level};
    if (!send_control_command_(CMD_SET_LEVEL, command, sizeof(command)))
      return false;
    this->refresh_level_ = true;
    return true;
  }

  // Compare a level reply with the last requested level. Resend it a few times
  // if the unit did not take it (a command can get lost on the line).
  void check_requested_level_(uint8_t reported)
  {
    if (this->requested_level_ < 0)
      return;
    for (uint8_t i = 0; i < this->queued_command_count_; i++)
    {
      if (this->queued_commands_[i].command == CMD_SET_LEVEL)
        return; // Not sent yet.
    }
    const uint32_t age = millis() - this->level_written_at_;
    if (reported == this->requested_level_ || age > LEVEL_CONFIRM_TIMEOUT_MS)
    {
      this->requested_level_ = -1;
      return;
    }
    // A reply to a poll sent before the level command still shows the old level.
    if (age < LEVEL_CONFIRM_MIN_MS)
      return;
    if (this->level_retries_ == 0)
    {
      ESP_LOGW(TAG, "Unit did not take level %d (reports %u)", this->requested_level_, reported);
      this->requested_level_ = -1;
      return;
    }
    this->level_retries_--;
    ESP_LOGW(TAG, "Unit reports level %u instead of %d, sending it again", reported, this->requested_level_);
    if (this->send_level_command_(static_cast<uint8_t>(this->requested_level_)))
      this->level_written_at_ = millis();
  }

  bool set_comfort_temperature_(float temperature)
  {
    if (!std::isfinite(temperature) || temperature < COMFOAIR_MIN_SUPPORTED_TEMP ||
        temperature > COMFOAIR_MAX_SUPPORTED_TEMP)
    {
      ESP_LOGI(TAG, "Ignoring invalid temperature request: %.1f", temperature);
      return false;
    }

    ESP_LOGI(TAG, "Setting temperature to: %.1f", temperature);
    {
      // Round to the unit's 0.5 degree steps; truncation turned 21.4999 into 21.0.
      uint8_t command[CMD_SET_COMFORT_TEMPERATURE_LENGTH] = {
          static_cast<uint8_t>(lroundf((temperature + 20.0f) * 2.0f))};
      if (!send_control_command_(CMD_SET_COMFORT_TEMPERATURE, command, sizeof(command)))
        return false;
      this->refresh_temperatures_ = true;
    }
    return true;
  }

  void set_fan_percentages()
  {
    if (!this->fan_levels_valid_)
    {
      ESP_LOGW(TAG, "Cannot change fan settings before a complete device response");
      return;
    }
    if (send_control_command_(CMD_SET_VENTILATION_LEVEL, this->fan_levels_, sizeof(this->fan_levels_)))
      this->refresh_level_ = true;
  }

  ComfoAirNumber *fan_level_entity_(uint8_t byte) const
  {
    ComfoAirNumber *const entities[] = {return_air_level_absent, return_air_level_low, return_air_level_medium,
                                        supply_air_level_absent, supply_air_level_low, supply_air_level_medium,
                                        return_air_level_high,   supply_air_level_high};
    return byte < 8 ? entities[byte] : nullptr;
  }

  // Byte in the 0xCF payload -> level (0 = absent .. 3 = high).
  static uint8_t fan_level_of_byte_(uint8_t byte)
  {
    static const uint8_t levels[8] = {0, 1, 2, 0, 1, 2, 3, 3};
    return levels[byte];
  }

  // Bytes of the same fan in the 0xCF payload, from absent to high.
  static const uint8_t *fan_side_bytes_(uint8_t byte)
  {
    static const uint8_t exhaust[4] = {0, 1, 2, 6};
    static const uint8_t supply[4] = {3, 4, 5, 7};
    return (byte == 0 || byte == 1 || byte == 2 || byte == 6) ? exhaust : supply;
  }

  // Validate one fan level like the ComfoSense does: absent is 0 or 15..97,
  // low 16..98, medium 17..99, high 18..100, and each level above the one below.
  bool fan_level_allowed_(uint8_t byte, float value) const
  {
    if (!std::isfinite(value) || std::floor(value) != value)
      return false;
    const uint8_t level = fan_level_of_byte_(byte);
    if (level == 0 && value == 0)
      return true;
    if (value < FAN_LEVEL_MIN[level] || value > FAN_LEVEL_MAX[level])
      return false;
    const uint8_t *side = fan_side_bytes_(byte);
    // A lower level of 0 (fan stopped while absent) puts no bound on the next one.
    if (level > 0 && this->fan_levels_[side[level - 1]] != 0 && value <= this->fan_levels_[side[level - 1]])
      return false;
    if (level < 3 && value >= this->fan_levels_[side[level + 1]])
      return false;
    return true;
  }

  // Write both absent levels (0xCF bytes 0 and 3) in one command.
  bool set_absent_levels_(uint8_t exhaust, uint8_t supply)
  {
    if (!this->fan_levels_valid_ || !this->fan_level_allowed_(0, exhaust) || !this->fan_level_allowed_(3, supply))
    {
      ESP_LOGW(TAG, "Absent level change to %u/%u %% rejected: need confirmed device settings and absent below low",
               exhaust, supply);
      return false;
    }
    if (this->fan_levels_[0] == exhaust && this->fan_levels_[3] == supply)
      return true;
    uint8_t candidate[sizeof(this->fan_levels_)];
    memcpy(candidate, this->fan_levels_, sizeof(candidate));
    candidate[0] = exhaust;
    candidate[3] = supply;
    if (!send_control_command_(CMD_SET_VENTILATION_LEVEL, candidate, sizeof(candidate)))
      return false;
    memcpy(this->fan_levels_, candidate, sizeof(candidate));
    this->refresh_level_ = true;
    return true;
  }

  // Leave Off: give a stopped absent level its last running value back.
  void restore_absent_levels_()
  {
    if (!this->climate_off_mode_ || !this->fan_levels_valid_)
      return;
    if (this->fan_levels_[0] != 0 && this->fan_levels_[3] != 0)
      return;
    this->set_absent_levels_(this->fan_levels_[0] != 0 ? this->fan_levels_[0] : this->absent_restore_[0],
                             this->fan_levels_[3] != 0 ? this->fan_levels_[3] : this->absent_restore_[1]);
  }

  bool set_fan_level_byte_(uint8_t byte, float value)
  {
    if (byte >= 8)
      return false;
    if (!this->fan_levels_valid_ || !this->fan_level_allowed_(byte, value))
    {
      ESP_LOGW(TAG,
               "Fan level change to %.1f rejected: need confirmed device settings, absent 0 or 15-97, low 16-98, "
               "medium 17-99, high 18-100, and every level above the one below",
               value);
      this->republish_fan_level_(byte);
      return false;
    }
    uint8_t candidate[sizeof(this->fan_levels_)];
    memcpy(candidate, this->fan_levels_, sizeof(candidate));
    candidate[byte] = static_cast<uint8_t>(value);
    if (!send_control_command_(CMD_SET_VENTILATION_LEVEL, candidate, sizeof(candidate)))
    {
      this->republish_fan_level_(byte);
      return false;
    }
    memcpy(this->fan_levels_, candidate, sizeof(candidate));
    this->refresh_level_ = true;
    return true;
  }

  // Undo a rejected change in the frontend.
  void republish_fan_level_(uint8_t byte)
  {
    ComfoAirNumber *entity = this->fan_level_entity_(byte);
    if (entity != nullptr && this->fan_levels_valid_)
      entity->publish_state(this->fan_levels_[byte]);
  }

  void set_fan_percentage_(ComfoAirNumber *entity, float value)
  {
    for (uint8_t i = 0; i < 8; i++)
    {
      if (this->fan_level_entity_(i) == entity)
      {
        this->set_fan_level_byte_(i, value);
        return;
      }
    }
  }

  bool set_time_delay_(uint8_t index, float value)
  {
    if (index >= SETTING_TIME_DELAY_COUNT)
      return false;
    if (!this->time_delays_valid_ || !std::isfinite(value) || std::floor(value) != value ||
        value < TIME_DELAY_MIN[index] || value > TIME_DELAY_MAX[index])
    {
      ESP_LOGW(TAG,
               "Time delay %u change to %.1f rejected: need confirmed device settings and an integer from %u to %u",
               index, value, TIME_DELAY_MIN[index], TIME_DELAY_MAX[index]);
      this->publish_time_delay_numbers_();
      return false;
    }
    uint8_t candidate[CMD_SET_TIME_DELAY_LENGTH];
    memcpy(candidate, this->time_delays_, sizeof(candidate));
    candidate[index] = static_cast<uint8_t>(value);
    if (!send_control_command_(CMD_SET_TIME_DELAY, candidate, sizeof(candidate)))
    {
      this->publish_time_delay_numbers_();
      return false;
    }
    memcpy(this->time_delays_, candidate, sizeof(candidate));
    this->refresh_time_delay_ = true;
    return true;
  }

  void publish_time_delay_numbers_()
  {
    if (!this->time_delays_valid_)
      return;
    for (uint8_t i = 0; i < SETTING_TIME_DELAY_COUNT; i++)
      if (this->time_delay_numbers_[i] != nullptr)
        this->time_delay_numbers_[i]->publish_state(this->time_delays_[i]);
  }

  void set_setting_number_(ComfoAirSettingNumber *entity, float value)
  {
    const uint8_t setting = entity->get_setting();
    if (setting < SETTING_TIME_DELAY_COUNT)
    {
      this->set_time_delay_(setting, value);
    }
    else if (setting == SETTING_COMFORT_TEMPERATURE)
    {
      if (!this->set_comfort_temperature_(value) && std::isfinite(this->target_temperature))
        entity->publish_state(this->target_temperature);
    }
  }

  // Installed options (status bytes 0, 1 and the bits of byte 4).
  static void option_location_(uint8_t option, uint8_t *byte, uint8_t *mask)
  {
    static const uint8_t bytes[OPTION_SETTING_COUNT] = {0, 1, 4, 4, 4, 4};
    static const uint8_t masks[OPTION_SETTING_COUNT] = {0, 0, 0x01, 0x02, 0x04, 0x40};
    *byte = bytes[option];
    *mask = masks[option];
  }

  // The status payload keeps the 0xD7 layout: 0xD6 bytes 0-5, 9 and 10.
  bool option_state_(uint8_t option) const
  {
    uint8_t byte, mask;
    option_location_(option, &byte, &mask);
    return mask == 0 ? this->status_payload_[byte] != 0 : (this->status_payload_[byte] & mask) != 0;
  }

  void publish_status_settings_()
  {
    if (!this->status_payload_valid_)
      return;
    for (uint8_t i = 0; i < OPTION_SETTING_COUNT; i++)
      if (this->option_switches_[i] != nullptr)
        this->option_switches_[i]->publish_state(this->option_state_(i));
    for (uint8_t i = SELECT_UNIT_TYPE; i <= SELECT_EWT; i++)
      this->publish_setting_select_(i);
  }

  bool set_option_(uint8_t option, bool state)
  {
    if (option >= OPTION_SETTING_COUNT)
      return false;
    if (!this->status_payload_valid_)
    {
      ESP_LOGW(TAG, "Option cannot be changed before the initial status is received");
      if (this->option_switches_[option] != nullptr)
        this->option_switches_[option]->publish_state(!state);
      return false;
    }
    uint8_t byte, mask;
    option_location_(option, &byte, &mask);
    uint8_t payload[sizeof(this->status_payload_)];
    memcpy(payload, this->status_payload_, sizeof(payload));
    if (mask == 0)
      payload[byte] = state ? 1 : 0;
    else
      payload[byte] = state ? (payload[byte] | mask) : (payload[byte] & ~mask);
    ESP_LOGI(TAG, "Setting option %u to %s", option, ONOFF(state));
    if (!this->send_control_command_(CMD_SET_STATUS, payload, sizeof(payload)))
    {
      this->publish_status_settings_();
      return false;
    }
    memcpy(this->status_payload_, payload, sizeof(payload));
    this->publish_status_settings_();
    this->refresh_status_ = true;
    return true;
  }

  static uint8_t setting_select_options_(uint8_t setting)
  {
    switch (setting)
    {
    case SELECT_UNIT_TYPE:
    case SELECT_ANALOG_PRIORITY:
      return 2;
    case SELECT_ENTHALPY:
    case SELECT_EWT:
      return 3;
    default:
      return 0;
    }
  }

  // Must match the options in __init__.py.
  static const char *setting_select_label_(uint8_t setting, uint8_t index)
  {
    static const char *const type[] = {"Left", "Right"};
    static const char *const enthalpy[] = {"Absent", "Present", "Present without sensor"};
    static const char *const ewt[] = {"Absent", "Regulated", "Unregulated"};
    static const char *const priority[] = {"Analog inputs", "Weekly program"};
    if (index >= setting_select_options_(setting))
      return nullptr;
    switch (setting)
    {
    case SELECT_UNIT_TYPE:
      return type[index];
    case SELECT_ENTHALPY:
      return enthalpy[index];
    case SELECT_EWT:
      return ewt[index];
    case SELECT_ANALOG_PRIORITY:
      return priority[index];
    default:
      return nullptr;
    }
  }

  // The raw device value behind each select, as an option index (-1 = unknown).
  int setting_select_index_(uint8_t setting) const
  {
    switch (setting)
    {
    case SELECT_UNIT_TYPE:
      return this->status_payload_valid_ ? static_cast<int>(this->status_payload_[2]) - 1 : -1;
    case SELECT_ENTHALPY:
      return this->status_payload_valid_ ? this->status_payload_[6] : -1;
    case SELECT_EWT:
      return this->status_payload_valid_ ? this->status_payload_[7] : -1;
    case SELECT_ANALOG_PRIORITY:
      return this->analog_values_valid_ ? this->analog_values_[18] : -1;
    default:
      return -1;
    }
  }

  void publish_setting_select_(uint8_t setting)
  {
    if (setting >= SELECT_SETTING_COUNT || this->setting_selects_[setting] == nullptr)
      return;
    const int index = this->setting_select_index_(setting);
    if (index < 0)
      return;
    if (const char *label = setting_select_label_(setting, static_cast<uint8_t>(index)))
      this->setting_selects_[setting]->publish_state(label);
    else
      ESP_LOGW(TAG, "Unsupported value %d for setting select %u", index, setting);
  }

  bool set_setting_select_(uint8_t setting, size_t index)
  {
    if (setting >= SELECT_SETTING_COUNT || index >= setting_select_options_(setting))
      return false;
    if (setting == SELECT_ANALOG_PRIORITY)
    {
      if (!this->analog_values_valid_)
      {
        ESP_LOGW(TAG, "Priority cannot be changed before the analog settings are received");
        return false;
      }
      uint8_t payload[CMD_SET_ANALOG_VALUES_LENGTH];
      memcpy(payload, this->analog_values_, sizeof(payload));
      payload[18] = static_cast<uint8_t>(index);
      if (!this->send_control_command_(CMD_SET_ANALOG_VALUES, payload, sizeof(payload)))
      {
        this->publish_setting_select_(setting);
        return false;
      }
      memcpy(this->analog_values_, payload, sizeof(payload));
      this->refresh_analog_ = true;
      this->publish_setting_select_(setting);
      return true;
    }
    if (!this->status_payload_valid_)
    {
      ESP_LOGW(TAG, "Setting cannot be changed before the initial status is received");
      return false;
    }
    static const uint8_t bytes[] = {2, 6, 7};
    static const uint8_t offsets[] = {1, 0, 0};
    uint8_t payload[sizeof(this->status_payload_)];
    memcpy(payload, this->status_payload_, sizeof(payload));
    payload[bytes[setting]] = static_cast<uint8_t>(index + offsets[setting]);
    ESP_LOGI(TAG, "Setting %s", setting_select_label_(setting, static_cast<uint8_t>(index)));
    if (!this->send_control_command_(CMD_SET_STATUS, payload, sizeof(payload)))
    {
      this->publish_setting_select_(setting);
      return false;
    }
    memcpy(this->status_payload_, payload, sizeof(payload));
    this->publish_setting_select_(setting);
    this->refresh_status_ = true;
    return true;
  }

  // --- TX functions ---

  // Build TX-array
  bool write_command_(const uint8_t command, const uint8_t *command_data, uint8_t command_data_length)
  {
    this->last_command_sent_ = false;
    if (command_data_length > MAX_PROTOCOL_DATA_SIZE)
    {
      ESP_LOGW(TAG, "Command 0x%02X payload is too large: %u", command, command_data_length);
      return false;
    }
    if (this->has_proxy_uart_ && !this->try_acquire_bus_(BusOwner::ESP))
    {
      ESP_LOGD(TAG, "Unit bus busy, deferring ESP command 0x%02X", command);
      return false;
    }
    this->expected_reply_ = response_for_command_(command);
    this->last_write_at_ = millis();
    this->panel_pause_used_ = true;

    uint8_t message_au8_au8[MAX_MESSAGE_SIZE]{};
    message_au8_au8[0] = 0x00;
    message_au8_au8[1] = command;
    message_au8_au8[2] = command_data_length;
    for (uint8_t idx_u8 = 0; idx_u8 < command_data_length; idx_u8++)
    {
      message_au8_au8[3 + idx_u8] = command_data[idx_u8];
    }
    this->txMessageTo_(*this, message_au8_au8);
    this->last_command_sent_ = true;
    return true;
  }

  void txMessageTo_(uart::UARTDevice &dst, uint8_t message_au8[] /*, tx_serial txPort_en */)
  {
    // add 2 bytes "START"
    // copy "COMMAND" and "SIZE"
    // copy "DATA" and double each 0x07 in data area
    // add "CHECKSUM" and escape it when needed
    // add 2 bytes "STOP"
    // transmit everything to Serial

    if (message_au8[2] == 0)
    {
      ESP_LOGV(TAG, "TX 0x%02X", message_au8[1]);
    }
    else
    {
      char hex[MAX_MESSAGE_SIZE * 3 + 1];
      hex_frame_(hex, message_au8 + 3, message_au8[2]);
      ESP_LOGV(TAG, "TX 0x%02X data %s", message_au8[1], hex);
    }

    uint8_t txBuffer_au8[MAX_MESSAGE_SIZE]; // TX buffer
    // Start
    txBuffer_au8[0] = 0x07;
    txBuffer_au8[1] = 0xF0;
    // Command
    txBuffer_au8[2] = message_au8[0];
    txBuffer_au8[3] = message_au8[1];
    // Size
    txBuffer_au8[4] = message_au8[2];
    // Data
    uint8_t idx_message_u8 = 3U;
    uint8_t idx_txBuffer_u8 = 5U;
    while (idx_message_u8 < message_au8[2] + 3)
    {
      // copy current byte
      txBuffer_au8[idx_txBuffer_u8] = message_au8[idx_message_u8];
      if (message_au8[idx_message_u8] == 0x07U)
      {
        // repeat 0x07 in TX
        idx_txBuffer_u8++;
        txBuffer_au8[idx_txBuffer_u8] = 0x07U;
      }
      idx_message_u8++;
      idx_txBuffer_u8++;
    }
    // Checksum
    const uint8_t checksum = calcChecksum_(message_au8);
    txBuffer_au8[idx_txBuffer_u8] = checksum;
    if (checksum == COMMAND_PREFIX)
    {
      idx_txBuffer_u8++;
      txBuffer_au8[idx_txBuffer_u8] = checksum;
    }
    idx_txBuffer_u8++;
    // Stop
    txBuffer_au8[idx_txBuffer_u8] = 0x07;
    idx_txBuffer_u8++;
    txBuffer_au8[idx_txBuffer_u8] = 0x0F;

    idx_txBuffer_u8++;
    dst.write_array(txBuffer_au8, idx_txBuffer_u8);
    dst.flush();
  }

  void txACK_(/* tx_serial txPort_en */)
  {
    write_byte(COMMAND_PREFIX);
    write_byte(COMMAND_HEAD_ACK);
    flush();
  }

  // RX & TX common checksum function
  uint8_t calcChecksum_(uint8_t message_au8[])
  {
    // Calculates checksum.
    // Doubled 0x07 has to be removed beforehand!
    uint16_t sum = 0xADU; // = 173
    uint8_t idx = 0U;

    while (idx <= message_au8[2] + 2)
    {
      // sum up all message bytes including
      // "Kommando", "Anzahl Daten" and "Daten"
      sum = sum + message_au8[idx];
      idx++;
    }

    // return only LSB of sum
    return ((uint8_t)sum);
  }

  // --- RX functions ---

  bool escaped_marker_(const uint8_t *buffer, uint8_t index) const
  {
    uint8_t prefixes = 0;
    while (index > 0 && buffer[--index] == COMMAND_PREFIX)
      prefixes++;
    return prefixes % 2 == 0;
  }

  bool rx_stop_(uint8_t *buffer, uint8_t index)
  {
    if (!escaped_marker_(buffer, index))
      return true;
    // A raw checksum of 0x07 followed by STOP also has an even prefix count.
    uint8_t candidate[MAX_MESSAGE_SIZE];
    memcpy(candidate, buffer, MAX_MESSAGE_SIZE);
    const uint8_t checksum_index = isolateRxMessage_(candidate, index);
    return checksum_index == candidate[2] + 3U && calcChecksum_(candidate) == candidate[checksum_index];
  }

  rx_status checkRx_(uint8_t rxBuffer[], uint8_t *index_u8, uint8_t rc)
  {
    /* Manage and analyze rx bytes.
      return indicates ACK or MESSAGE.
    */
    rx_status return_val = RX_STATUS_DEFAULT;

    // store received byte in array
    rxBuffer[*index_u8] = rc;

    // analyze array

    // Two possible message beginnings:
    // 1. 0x07 0xF3 -> is an ACK
    // 2. 0x07 0xF0 -> is the beginning of an actual message which has to end with 0x07 0x0F

    if (*index_u8 == 1U && rxBuffer[0] == 0x07 && rxBuffer[1] == 0xF3)
    {
      // received ACK
      return_val = RX_STATUS_RECEIVED_ACK;
      *index_u8 = 0U;
    }
    else if (*index_u8 > 1U && !escaped_marker_(rxBuffer, *index_u8) && rxBuffer[*index_u8 - 1] == 0x07 &&
             rxBuffer[*index_u8] == 0xF3)
    {
      // received ACK
      return_val = RX_STATUS_RECEIVED_ACK;
      *index_u8 = 0U;
    }
    else if (*index_u8 > 1U && !escaped_marker_(rxBuffer, *index_u8) && rxBuffer[*index_u8 - 1] == 0x07 &&
             rxBuffer[*index_u8] == 0xF0)
    {
      // This has to be the start of a new message.
      //
      // This assumption is true as long as there is no Kommando 0x.. 0x07
      // followed by a size of 0xF0. But afaik the Kommando 0x00 0x07 is of
      // size 3 and other 0x.. 0x07 commands are unknown.
      rxBuffer[0] = 0x07;
      rxBuffer[1] = 0xF0;
      *index_u8 = 2U;
      return_val = RX_STATUS_RECEIVED_START_OF_MESSAGE;
    }
    else if (*index_u8 == 4U && rxBuffer[0] == 0x07 && rxBuffer[1] == 0xF0 && rxBuffer[4] > MAX_PROTOCOL_DATA_SIZE)
    {
      ESP_LOGW(TAG, "RX payload is too large: %u", rxBuffer[4]);
      return_val = RX_STATUS_RECEIVED_INVALID_MESSAGE;
      *index_u8 = 0U;
    }
    else if (*index_u8 >= 7U && rxBuffer[0] == 0x07 && rxBuffer[1] == 0xF0 && rxBuffer[*index_u8 - 1] == 0x07 &&
             rxBuffer[*index_u8] == 0x0F && rx_stop_(rxBuffer, *index_u8))
    {
      // new message received:
      // remove "START" and "STOP" plus
      // eliminate double 0x07 within data area
      // Keep the raw frame for the diagnostic below; isolation works in place.
      uint8_t raw[MAX_MESSAGE_SIZE];
      const uint8_t raw_length = *index_u8 + 1U;
      memcpy(raw, rxBuffer, raw_length);
      const uint8_t checksum_index = isolateRxMessage_(rxBuffer, *index_u8);
      const uint8_t expected_checksum_index = rxBuffer[2] + 3U;

      if (checksum_index != expected_checksum_index)
      {
        char hex[MAX_MESSAGE_SIZE * 3 + 1];
        hex_frame_(hex, raw, raw_length);
        ESP_LOGW(TAG, "RX length mismatch for command 0x%02X: expected %u data bytes, frame %s", rxBuffer[1],
                 rxBuffer[2], hex);
        return_val = RX_STATUS_RECEIVED_INVALID_MESSAGE;
        *index_u8 = 0U;
      }
      else if (calcChecksum_(rxBuffer) == rxBuffer[checksum_index])
      {
        // message is valid
        return_val = RX_STATUS_RECEIVED_MESSAGE;
        *index_u8 = 0U;
      }
      else
      {
        // message invalid
        return_val = RX_STATUS_RECEIVED_INVALID_MESSAGE;
        ESP_LOGD(TAG, "RX checksum mismatch for command 0x%02X: calculated %02X, received %02X", rxBuffer[1],
                 calcChecksum_(rxBuffer), rxBuffer[checksum_index]);
        *index_u8 = 0U;
      }
    }
    else
    {
      return_val = RX_STATUS_WRAPPED_BUFFER_INDEX;
      *index_u8 = (1 + *index_u8) % MAX_MESSAGE_SIZE;
    }
    return return_val;
  }

  // Log the data of a reply the component does not decode (often one the
  // ComfoSense asked for), only when it differs from the last one seen.
  void log_undecoded_reply_(uint8_t command, const uint8_t *data, uint8_t length)
  {
#if ESPHOME_LOG_LEVEL >= ESPHOME_LOG_LEVEL_VERBOSE
    if (length > MAX_MESSAGE_SIZE)
      length = MAX_MESSAGE_SIZE;
    uint32_t hash = 2166136261u; // FNV-1a
    for (uint8_t i = 0; i < length; i++)
      hash = (hash ^ data[i]) * 16777619u;
    hash ^= length;
    uint8_t slot = 0;
    while (slot < this->undecoded_reply_count_ && this->undecoded_replies_[slot].command != command)
      slot++;
    if (slot < this->undecoded_reply_count_)
    {
      if (this->undecoded_replies_[slot].hash == hash)
        return;
    }
    else if (slot < MAX_UNDECODED_REPLIES)
    {
      this->undecoded_reply_count_++;
    }
    if (slot < MAX_UNDECODED_REPLIES)
      this->undecoded_replies_[slot] = {command, hash};
    char hex[MAX_MESSAGE_SIZE * 3 + 1];
    hex_frame_(hex, data, length);
    ESP_LOGV(TAG, "Reply 0x%02X not decoded, %u data bytes: %s", command, length, hex);
#endif
  }

  // "07 F0 00 ..." for diagnostics; out needs 3 bytes per input byte plus one.
  static void hex_frame_(char *out, const uint8_t *data, uint8_t length)
  {
    static const char digits[] = "0123456789ABCDEF";
    char *p = out;
    for (uint8_t i = 0; i < length; i++)
    {
      if (i != 0)
        *p++ = ' ';
      *p++ = digits[data[i] >> 4];
      *p++ = digits[data[i] & 0x0F];
    }
    *p = 0;
  }

  uint8_t isolateRxMessage_(uint8_t rxBuffer[], uint8_t size)
  {
    // remove "START" (2 bytes)
    // copy "COMMAND" and "SIZE" (3 bytes)
    // copy "DATA" while removing doubled 0x07 in data area if applicable
    // copy "Checksum"
    // remove/ignore "STOP" (2 bytes)
    // return resulting size of array
    uint8_t read_idx_u8 = 2U; // skip/remove/ignore "START"-bytes
    uint8_t write_idx_u8 = 0U;

    // copy "COMAND" and "SIZE"
    while (read_idx_u8 < 5U)
    {
      rxBuffer[write_idx_u8] = rxBuffer[read_idx_u8];
      read_idx_u8++;
      write_idx_u8++;
    }

    // copy "DATA" while removing doubled 0x07 in data area if applicable
    while (((write_idx_u8 - 3U) < rxBuffer[2]) && (read_idx_u8 < size - 2))
    {
      rxBuffer[write_idx_u8] = rxBuffer[read_idx_u8];
      if ((rxBuffer[read_idx_u8] == 0x07U) && (rxBuffer[read_idx_u8 + 1U] == 0x07U))
      {
        // skip next byte which is expected to be 0x07 according to reverse
        // engineered protocol
        read_idx_u8++;
      }
      read_idx_u8++;
      write_idx_u8++;
    }

    // copy "Checksum". Some implementations send a checksum of 0x07 raw,
    // while others escape it like payload data. Accept both forms.
    if (read_idx_u8 == size - 3U && rxBuffer[read_idx_u8] == COMMAND_PREFIX &&
        rxBuffer[read_idx_u8 + 1U] == COMMAND_PREFIX)
    {
      rxBuffer[write_idx_u8] = COMMAND_PREFIX;
    }
    else if (read_idx_u8 == size - 2U)
    {
      rxBuffer[write_idx_u8] = rxBuffer[read_idx_u8];
    }
    else
    {
      return MAX_MESSAGE_SIZE;
    }
    // return resulting size of array
    return (write_idx_u8);
  }

  bool parseRxMessage_(uint8_t *message_au8)
  {
    // message_au8[0] = 0x00
    // message_au8[1] = command byte
    // message_au8[2] = data_length
    // message_au8[3] = first byte of data

    uint8_t msg_command_u8 = message_au8[COMMAND_IDX_MSG_ID - 2]; // -2 because prefix is removed from data
    uint8_t msg_length_u8 = message_au8[COMMAND_IDX_PROTOCOL_LENGTH - 2];
    uint8_t *msg_data = &message_au8[COMMAND_IDX_PROTOCOL_DATA_AREA - 2];

    uint8_t minimum_length;
    switch (msg_command_u8)
    {
    case RES_GET_BOOTLOADER_VERSION:
    case RES_GET_FIRMWARE_VERSION:
      minimum_length = 3;
      break;
    case RES_GET_CONNECTOR_BOARD_VERSION:
      minimum_length = 2;
      break;
    case RES_GET_FAN_STATUS:
      minimum_length = 6;
      break;
    case RES_GET_VALVE_STATUS:
    case RES_GET_TEMPERATURE_STATUS:
      minimum_length = 4;
      break;
    case RES_GET_BYPASS_CONTROL_STATUS:
      minimum_length = 7;
      break;
    case RES_GET_SENSOR_DATA:
      minimum_length = 1;
      break;
    case RES_GET_VENTILATION_LEVEL:
      minimum_length = 12;
      break;
    case RES_GET_FAULTS:
    case RES_GET_TEMPERATURES:
      minimum_length = 9;
      break;
    case RES_GET_STATUS:
      minimum_length = 11;
      break;
    case RES_GET_OPERATION_HOURS:
      minimum_length = 20;
      break;
    case RES_GET_PREHEATING_STATUS:
      minimum_length = 6;
      break;
    case RES_GET_TIME_DELAY:
      minimum_length = 8;
      break;
    case RES_GET_INPUTS:
      minimum_length = 2;
      break;
    case RES_GET_ANALOG_VALUES:
      minimum_length = CMD_SET_ANALOG_VALUES_LENGTH;
      break;
    case RES_SET_RS232_MODE:
      // Also sent to a wall panel that polls 0x33; log only changes.
      if (message_au8[0] == 0 && msg_length_u8 >= 1 && msg_data[0] != this->rs232_mode_)
      {
        ESP_LOGI(TAG, "Unit reports RS232 mode %u", msg_data[0]);
        this->rs232_mode_ = msg_data[0];
      }
      this->log_undecoded_reply_(msg_command_u8, msg_data, msg_length_u8);
      return false;
    default:
      this->log_undecoded_reply_(msg_command_u8, msg_data, msg_length_u8);
      return false;
    }
    if (message_au8[0] != 0 || msg_length_u8 < minimum_length)
    {
      ESP_LOGW(TAG, "Ignoring response 0x%02X with %u data bytes, need %u", msg_command_u8, msg_length_u8,
               minimum_length);
      return false;
    }

    switch (msg_command_u8)
    {
    case RES_GET_BOOTLOADER_VERSION:
      memcpy(bootloader_version_, msg_data, std::min<size_t>(msg_length_u8, sizeof(bootloader_version_)));
      if (!bootloader_version_received_)
      {
        bootloader_version_received_ = true;
        log_bootloader_version_();
      }
      if (bootloader_version != nullptr)
        bootloader_version->publish_state(version_text_(bootloader_version_, 3, true));
      break;
    case RES_GET_FIRMWARE_VERSION:
      memcpy(firmware_version_, msg_data, std::min<size_t>(msg_length_u8, sizeof(firmware_version_)));
      if (!firmware_version_received_)
      {
        firmware_version_received_ = true;
        log_firmware_version_();
      }
      if (firmware_version != nullptr)
        firmware_version->publish_state(version_text_(firmware_version_, 3, true));
      break;
    case RES_GET_CONNECTOR_BOARD_VERSION:
      memcpy(connector_board_version_, msg_data, std::min<size_t>(msg_length_u8, sizeof(connector_board_version_)));
      if (!connector_board_version_received_)
      {
        connector_board_version_received_ = true;
        log_connector_board_version_();
      }
      if (connector_board_version != nullptr)
        connector_board_version->publish_state(version_text_(connector_board_version_, 2, false));
      if (cc_ease_version != nullptr && msg_length_u8 >= 13 && connector_board_version_[12] != 0)
      {
        char buffer[16];
        snprintf(buffer, sizeof(buffer), "v%d.%02d", connector_board_version_[12] >> 4,
                 connector_board_version_[12] & 0x0f);
        cc_ease_version->publish_state(buffer);
      }
      break;
    case RES_GET_FAN_STATUS:
    {
      if (intake_fan_speed != nullptr)
      {
        intake_fan_speed->publish_state(msg_data[0]);
      }
      if (exhaust_fan_speed != nullptr)
      {
        exhaust_fan_speed->publish_state(msg_data[1]);
      }
      if (intake_fan_speed_rpm != nullptr)
      {
        const uint16_t intake_period = static_cast<uint16_t>(msg_data[2] << 8 | msg_data[3]);
        intake_fan_speed_rpm->publish_state(intake_period == 0 ? 0 : static_cast<int>(1875000.0f / intake_period));
      }
      if (exhaust_fan_speed_rpm != nullptr)
      {
        const uint16_t exhaust_period = static_cast<uint16_t>(msg_data[4] << 8 | msg_data[5]);
        exhaust_fan_speed_rpm->publish_state(exhaust_period == 0 ? 0 : static_cast<int>(1875000.0f / exhaust_period));
      }
      break;
    }
    case RES_GET_VALVE_STATUS:
    {
      this->bypass_position_ = msg_data[0];
      if (bypass_valve != nullptr)
      {
        bypass_valve->publish_state(msg_data[0]);
      }
      if (bypass_valve_open != nullptr)
      {
        bypass_valve_open->publish_state(msg_data[0] != 0);
      }
      // Value 2 means unknown; do not publish it as a false closed state.
      if (preheating_state != nullptr && msg_data[1] <= 1)
      {
        preheating_state->publish_state(msg_data[1] == 1);
      }
      if (motor_current_bypass != nullptr)
      {
        motor_current_bypass->publish_state(msg_data[2]);
      }
      if (motor_current_preheating != nullptr)
      {
        motor_current_preheating->publish_state(msg_data[3]);
      }
      break;
    }
    case RES_GET_BYPASS_CONTROL_STATUS:
    {
      if (bypass_factor != nullptr)
      {
        bypass_factor->publish_state(msg_data[2]);
      }
      if (bypass_step != nullptr)
      {
        bypass_step->publish_state(msg_data[3]);
      }
      if (bypass_correction != nullptr)
      {
        bypass_correction->publish_state(msg_data[4]);
      }
      if (summer_mode != nullptr)
      {
        summer_mode->publish_state(msg_data[6] != 0);
      }
      break;
    }
    case RES_GET_TEMPERATURE_STATUS:
    {
      // T1 / outside air
      if (outside_air_temperature != nullptr)
      {
        outside_air_temperature->publish_state((float)msg_data[0] / 2.0f - 20.0f);
      }
      // T2 / supply air
      if (supply_air_temperature != nullptr)
      {
        supply_air_temperature->publish_state((float)msg_data[1] / 2.0f - 20.0f);
      }
      // T3 / return air
      if (return_air_temperature != nullptr)
      {
        return_air_temperature->publish_state((float)msg_data[2] / 2.0f - 20.0f);
      }
      // T4 / exhaust air
      if (exhaust_air_temperature != nullptr)
      {
        exhaust_air_temperature->publish_state((float)msg_data[3] / 2.0f - 20.0f);
      }
      break;
    }
    case RES_GET_SENSOR_DATA:
    {
      if (enthalpy_temperature != nullptr)
      {
        // Status 2 is an enthalpy exchanger without a temperature sensor.
        enthalpy_temperature->publish_state(
            status_payload_valid_ && status_payload_[6] == 1 ? (float)msg_data[0] / 2.0f - 20.0f : NAN);
      }
      break;
    }
    case RES_GET_VENTILATION_LEVEL:
    {
      this->level_reply_wanted_ = false;
      ESP_LOGD(TAG, "Level %02X", msg_data[8]);
      ESP_LOGV(
          TAG, "Off ab %i - Off zu %i - Low ab %i - Low zu %i - Middle ab %i - Middle zu %i - High ab %i - High zu %i",
          msg_data[0], msg_data[3], msg_data[1], msg_data[4], msg_data[2], msg_data[5], msg_data[10], msg_data[11]);

      if (return_air_level != nullptr)
      {
        return_air_level->publish_state(msg_data[6]);
      }
      if (supply_air_level != nullptr)
      {
        supply_air_level->publish_state(msg_data[7]);
      }

      // Byte from command 0x99 minus 1: Auto=-1, Absent=0, Low=1, Medium=2, High=3.
      if (ventilation_level != nullptr)
      {
        ventilation_level->publish_state(static_cast<int>(msg_data[8]) - 1);
      }

      this->check_requested_level_(msg_data[8]);

      // Remember running absent levels, so leaving Off can restore them.
      if (msg_data[0] != 0 && msg_data[0] <= 100)
        this->absent_restore_[0] = msg_data[0];
      if (msg_data[3] != 0 && msg_data[3] <= 100)
        this->absent_restore_[1] = msg_data[3];

      // Fan Speed. Absent is a fan mode (Quiet, or its custom name). Mode Off
      // is only offered on request: Absent with both absent levels at 0 %.
      mode = (this->climate_off_mode_ && msg_data[8] == 0x01 && msg_data[0] == 0 && msg_data[3] == 0)
                 ? climate::CLIMATE_MODE_OFF
                 : climate::CLIMATE_MODE_FAN_ONLY;
      switch (msg_data[8])
      {
      case 0x00:
        this->set_fan_mode_(climate::CLIMATE_FAN_AUTO);
        break;
      case 0x01:
        if (this->absent_fan_mode_name_ != nullptr)
          this->set_custom_fan_mode_(this->absent_fan_mode_name_);
        else
          this->set_fan_mode_(climate::CLIMATE_FAN_QUIET);
        break;
      case 0x02:
        this->set_fan_mode_(climate::CLIMATE_FAN_LOW);
        break;
      case 0x03:
        this->set_fan_mode_(climate::CLIMATE_FAN_MEDIUM);
        break;
      case 0x04:
        this->set_fan_mode_(climate::CLIMATE_FAN_HIGH);
        break;
      }

      bool fan_write_queued = false;
      for (uint8_t i = 0; i < this->queued_command_count_; i++)
        fan_write_queued |= this->queued_commands_[i].command == CMD_SET_VENTILATION_LEVEL;
      if (!fan_write_queued)
      {
        const uint8_t indexes[] = {0, 1, 2, 3, 4, 5, 10, 11};
        this->fan_levels_valid_ = true;
        for (uint8_t i = 0; i < 8; i++)
        {
          this->fan_levels_[i] = msg_data[indexes[i]];
          this->fan_levels_valid_ &= this->fan_levels_[i] <= 100;
        }
        this->fan_levels_[8] = 0;
      }
      // Sent again: keep the values written, not the unit's old ones.
      if (this->check_written_fan_levels_(msg_data))
        memcpy(this->fan_levels_, this->fan_levels_expected_, sizeof(this->fan_levels_));

      if (return_air_level_absent != nullptr)
        return_air_level_absent->publish_state(msg_data[0]);
      if (return_air_level_low != nullptr)
        return_air_level_low->publish_state(msg_data[1]);
      if (return_air_level_medium != nullptr)
        return_air_level_medium->publish_state(msg_data[2]);
      if (return_air_level_high != nullptr)
        return_air_level_high->publish_state(msg_data[10]);
      if (supply_air_level_absent != nullptr)
        supply_air_level_absent->publish_state(msg_data[3]);
      if (supply_air_level_low != nullptr)
        supply_air_level_low->publish_state(msg_data[4]);
      if (supply_air_level_medium != nullptr)
        supply_air_level_medium->publish_state(msg_data[5]);
      if (supply_air_level_high != nullptr)
        supply_air_level_high->publish_state(msg_data[11]);

      publish_state();

      // Supply air fan active (1 = active / 0 = inactive)
      if (supply_fan_active != nullptr)
      {
        supply_fan_active->publish_state(msg_data[9] == 1);
      }
      break;
    }
    case RES_GET_FAULTS:
    {
      // EA (byte 9) and high A (byte 13) are optional.
      const uint8_t status = msg_data[8];
      if (filter_status != nullptr)
      {
        filter_status->publish_state(status == 0 ? "Ok" : (status == 1 ? "Full" : "Unknown"));
      }
      if (error_status != nullptr)
      {
        std::string faults;
        this->append_fault_bits_(faults, msg_data[0], "A", 1);
        this->append_fault_bits_(faults, msg_data[1], "E", 1);
        if (msg_length_u8 >= 10)
          this->append_fault_bits_(faults, msg_data[9], "EA", 1);
        if (msg_length_u8 >= 14)
          this->append_fault_ahigh_(faults, msg_data[13]);
        error_status->publish_state(faults.empty() ? "None" : faults);
      }
      // Fault history (P71..P73): A, E, EA and high A bytes of each entry.
      text_sensor::TextSensor *history[3] = {last_error, second_last_error, third_last_error};
      for (uint8_t i = 0; i < 3; i++)
      {
        if (history[i] == nullptr)
          continue;
        std::string faults;
        this->append_fault_bits_(faults, msg_data[2 + 2 * i], "A", 1);
        this->append_fault_bits_(faults, msg_data[3 + 2 * i], "E", 1);
        if (msg_length_u8 >= 11 + i)
          this->append_fault_bits_(faults, msg_data[10 + i], "EA", 1);
        if (msg_length_u8 >= 15 + i)
          this->append_fault_ahigh_(faults, msg_data[14 + i]);
        history[i]->publish_state(faults.empty() ? "None" : faults);
      }
      // Keep the binary sensor unknown when the protocol does not report a valid OK/full value.
      if (filter_status_full != nullptr && status <= 1)
      {
        filter_status_full->publish_state(status == 1);
      }
      break;
    }
    case RES_GET_TEMPERATURES:
    {
      // comfort temperature
      target_temperature = (float)msg_data[0] / 2.0f - 20.0f;

      // T1 / outside air
      if (outside_air_temperature != nullptr && msg_data[5] & 0x01)
      {
        outside_air_temperature->publish_state((float)msg_data[1] / 2.0f - 20.0f);
      }
      // T2 / supply air
      if (supply_air_temperature != nullptr && msg_data[5] & 0x02)
      {
        supply_air_temperature->publish_state((float)msg_data[2] / 2.0f - 20.0f);
      }
      // T3 / return air
      if (return_air_temperature != nullptr && msg_data[5] & 0x04)
      {
        return_air_temperature->publish_state((float)msg_data[3] / 2.0f - 20.0f);
      }
      // T4 / continued air
      if (exhaust_air_temperature != nullptr && msg_data[5] & 0x08)
      {
        exhaust_air_temperature->publish_state((float)msg_data[4] / 2.0f - 20.0f);
      }
      // EWT
      if (ewt_temperature != nullptr && msg_data[5] & 0x10)
      {
        ewt_temperature->publish_state((float)msg_data[6] / 2.0f - 20.0f);
      }
      // reheating
      if (reheating_temperature != nullptr && msg_data[5] & 0x20)
      {
        reheating_temperature->publish_state((float)msg_data[7] / 2.0f - 20.0f);
      }
      // kitchen hood
      if (kitchen_hood_temperature != nullptr && msg_data[5] & 0x40)
      {
        kitchen_hood_temperature->publish_state((float)msg_data[8] / 2.0f - 20.0f);
      }
      const uint8_t source = this->climate_use_supply_air_ ? 2 : 3;
      const uint8_t presence_bit = this->climate_use_supply_air_ ? 0x02 : 0x04;
      // Prefer the configured sensor's filtered state (moving average by
      // default), so the climate shows the same smoothed value as the sensor.
      sensor::Sensor *source_sensor = this->climate_use_supply_air_ ? supply_air_temperature : return_air_temperature;
      if (!(msg_data[5] & presence_bit))
        current_temperature = NAN;
      else if (source_sensor != nullptr && source_sensor->has_state() && !std::isnan(source_sensor->state))
        current_temperature = source_sensor->state;
      else
        current_temperature = (float)msg_data[source] / 2.0f - 20.0f;
      publish_state();
      if (comfort_temperature_number_ != nullptr)
        comfort_temperature_number_->publish_state(target_temperature);
      this->publish_efficiency_(msg_data);
      break;
    }
    case RES_GET_STATUS:
    {
      if (preheating_present != nullptr)
      {
        preheating_present->publish_state(msg_data[0]);
      }

      if (bypass_present != nullptr)
      {
        bypass_present->publish_state(msg_data[1]);
      }

      if (type != nullptr)
      {
        type->publish_state(msg_data[2] == 1 ? "Left" : (msg_data[2] == 2 ? "Right" : "Unknown"));
      }

      publish_size_entities_(msg_data[3]);

      if (options_present != nullptr)
      {
        options_present->publish_state(msg_data[4]);
      }

      if (fireplace_present != nullptr)
      {
        fireplace_present->publish_state(msg_data[4] & 0x01);
      }

      if (kitchen_hood_present != nullptr)
      {
        kitchen_hood_present->publish_state(msg_data[4] & 0x02);
      }

      if (postheating_present != nullptr)
      {
        postheating_present->publish_state(msg_data[4] & 0x04);
      }

      if (postheating_pwm_mode_present != nullptr)
      {
        postheating_pwm_mode_present->publish_state(msg_data[4] & 0x40);
      }

      if (p10_active != nullptr)
      {
        p10_active->publish_state(msg_data[6] & 0x01);
      }

      if (p11_active != nullptr)
      {
        p11_active->publish_state(msg_data[6] & 0x02);
      }

      if (p12_active != nullptr)
      {
        p12_active->publish_state(msg_data[6] & 0x04);
      }

      if (p13_active != nullptr)
      {
        p13_active->publish_state(msg_data[6] & 0x08);
      }

      if (p14_active != nullptr)
      {
        p14_active->publish_state(msg_data[6] & 0x10);
      }

      if (p15_active != nullptr)
      {
        p15_active->publish_state(msg_data[6] & 0x20);
      }

      if (p16_active != nullptr)
      {
        p16_active->publish_state(msg_data[6] & 0x40);
      }

      if (p17_active != nullptr)
      {
        p17_active->publish_state(msg_data[6] & 0x80);
      }

      if (p18_active != nullptr)
      {
        p18_active->publish_state(msg_data[7] & 0x01);
      }

      if (p19_active != nullptr)
      {
        p19_active->publish_state(msg_data[7] & 0x02);
      }

      if (p90_active != nullptr)
      {
        p90_active->publish_state(msg_data[8] & 0x01);
      }

      if (p91_active != nullptr)
      {
        p91_active->publish_state(msg_data[8] & 0x02);
      }

      if (p92_active != nullptr)
      {
        p92_active->publish_state(msg_data[8] & 0x04);
      }

      if (p93_active != nullptr)
      {
        p93_active->publish_state(msg_data[8] & 0x08);
      }

      if (p94_active != nullptr)
      {
        p94_active->publish_state(msg_data[8] & 0x10);
      }

      if (p95_active != nullptr)
      {
        p95_active->publish_state(msg_data[8] & 0x20);
      }

      if (p96_active != nullptr)
      {
        p96_active->publish_state(msg_data[8] & 0x40);
      }

      if (p97_active != nullptr)
      {
        p97_active->publish_state(msg_data[8] & 0x80);
      }

      if (enthalpy_present != nullptr)
      {
        enthalpy_present->publish_state(msg_data[9]);
      }
      if (enthalpy_temperature != nullptr && msg_data[9] != 1)
      {
        enthalpy_temperature->publish_state(NAN);
      }

      if (ewt_present != nullptr)
      {
        ewt_present->publish_state(msg_data[10]);
      }

      if (msg_length_u8 >= 11)
      {
        status_payload_[0] = msg_data[0];
        status_payload_[1] = msg_data[1];
        status_payload_[2] = msg_data[2];
        status_payload_[3] = msg_data[3];
        status_payload_[4] = msg_data[4];
        status_payload_[5] = msg_data[5];
        status_payload_[6] = msg_data[9];
        status_payload_[7] = msg_data[10];
        status_payload_valid_ = true;
        this->publish_status_settings_();
      }
      else
      {
        status_payload_valid_ = false;
      }
      break;
    }
    case RES_GET_OPERATION_HOURS:
    {
      if (level0_hours != nullptr)
      {
        level0_hours->publish_state((msg_data[0] << 16) | (msg_data[1] << 8) | msg_data[2]);
      }

      if (level1_hours != nullptr)
      {
        level1_hours->publish_state((msg_data[3] << 16) | (msg_data[4] << 8) | msg_data[5]);
      }

      if (level2_hours != nullptr)
      {
        level2_hours->publish_state((msg_data[6] << 16) | (msg_data[7] << 8) | msg_data[8]);
      }

      if (level3_hours != nullptr)
      {
        level3_hours->publish_state((msg_data[17] << 16) | (msg_data[18] << 8) | msg_data[19]);
      }

      if (frost_protection_hours != nullptr)
      {
        frost_protection_hours->publish_state((msg_data[9] << 8) | msg_data[10]);
      }

      if (bypass_open_hours != nullptr)
      {
        bypass_open_hours->publish_state((msg_data[13] << 8) | msg_data[14]);
      }

      if (preheating_hours != nullptr)
      {
        preheating_hours->publish_state((msg_data[11] << 8) | msg_data[12]);
      }

      if (filter_hours != nullptr)
      {
        filter_hours->publish_state((msg_data[15] << 8) | msg_data[16]);
      }
      break;
    }
    case RES_GET_PREHEATING_STATUS:
    {
      if (preheating_valve != nullptr)
      {
        std::string name_preheating_valve;
        switch (msg_data[0])
        {
        case 0:
          name_preheating_valve = "Closed";
          break;

        case 1:
          name_preheating_valve = "Open";
          break;

        default:
          name_preheating_valve = "Unknown";
          break;
        }
        preheating_valve->publish_state(name_preheating_valve);
      }

      this->frost_active_ = msg_data[1] != 0;
      this->frost_state_known_ = true;
      if (frost_protection_active != nullptr)
      {
        frost_protection_active->publish_state(msg_data[1] != 0);
      }

      if (preheating_active != nullptr && msg_data[2] <= 1)
      {
        preheating_active->publish_state(msg_data[2] == 1);
      }

      if (frost_protection_minutes != nullptr)
      {
        frost_protection_minutes->publish_state((msg_data[3] << 8) | msg_data[4]);
      }

      if (frost_protection_level != nullptr)
      {
        std::string name_frost_protection_level;
        switch (msg_data[5])
        {
        case 0:
          name_frost_protection_level = "GuaranteedProtection";
          break;

        case 1:
          name_frost_protection_level = "HighProtection";
          break;

        case 2:
          name_frost_protection_level = "NominalProtection";
          break;

        case 3:
          name_frost_protection_level = "Economy";
          break;

        default:
          name_frost_protection_level = "Unknown";
          break;
        }
        frost_protection_level->publish_state(name_frost_protection_level);
      }
      break;
    }
    case RES_GET_TIME_DELAY:
    {
      if (bathroom_switch_on_delay_minutes != nullptr)
      {
        bathroom_switch_on_delay_minutes->publish_state(msg_data[0]);
      }

      if (bathroom_switch_off_delay_minutes != nullptr)
      {
        bathroom_switch_off_delay_minutes->publish_state(msg_data[1]);
      }

      if (l1_switch_off_delay_minutes != nullptr)
      {
        l1_switch_off_delay_minutes->publish_state(msg_data[2]);
      }

      if (boost_ventilation_minutes != nullptr)
      {
        boost_ventilation_minutes->publish_state(msg_data[3]);
      }

      if (filter_warning_weeks != nullptr)
      {
        filter_warning_weeks->publish_state(msg_data[4]);
      }

      if (rf_high_time_short_minutes != nullptr)
      {
        rf_high_time_short_minutes->publish_state(msg_data[5]);
      }

      if (rf_high_time_long_minutes != nullptr)
      {
        rf_high_time_long_minutes->publish_state(msg_data[6]);
      }

      if (extractor_hood_switch_off_delay_minutes != nullptr)
      {
        extractor_hood_switch_off_delay_minutes->publish_state(msg_data[7]);
      }

      bool delay_write_queued = false;
      for (uint8_t i = 0; i < this->queued_command_count_; i++)
        delay_write_queued |= this->queued_commands_[i].command == CMD_SET_TIME_DELAY;
      if (!delay_write_queued)
      {
        memcpy(this->time_delays_, msg_data, sizeof(this->time_delays_));
        this->time_delays_valid_ = true;
      }
      this->publish_time_delay_numbers_();
      break;
    }
    case RES_GET_INPUTS:
    {
      binary_sensor::BinarySensor *step_switches[2] = {l1_switch_input, l2_switch_input};
      for (uint8_t i = 0; i < 2; i++)
        if (step_switches[i] != nullptr)
          step_switches[i]->publish_state(msg_data[0] & (1u << i));
      binary_sensor::BinarySensor *inputs[5] = {bathroom_switch_input, kitchen_hood_switch_input, external_filter_input,
                                                heat_recovery_input, bathroom_switch_2_input};
      for (uint8_t i = 0; i < 5; i++)
        if (inputs[i] != nullptr)
          inputs[i]->publish_state(msg_data[1] & (1u << i));
      break;
    }
    case RES_GET_ANALOG_VALUES:
    {
      bool analog_write_queued = false;
      for (uint8_t i = 0; i < this->queued_command_count_; i++)
        analog_write_queued |= this->queued_commands_[i].command == CMD_SET_ANALOG_VALUES;
      if (!analog_write_queued)
      {
        memcpy(this->analog_values_, msg_data, sizeof(this->analog_values_));
        this->analog_values_valid_ = true;
      }
      this->publish_setting_select_(SELECT_ANALOG_PRIORITY);
      break;
    }
    }
    this->last_valid_response_ = millis();
    this->has_valid_response_ = true;
    return true;
  }

  // --- getter ---

  void check_communication_()
  {
    const uint32_t now = millis();
    if (now - this->last_health_check_ < 1000)
      return;
    this->last_health_check_ = now;
    const uint32_t age = now - (this->has_valid_response_ ? this->last_valid_response_ : this->started_at_);
    const bool online = this->has_valid_response_ && age <= this->communication_timeout_;
    if (this->connected != nullptr)
      this->connected->publish_state(online);
    if (this->response_age != nullptr)
      this->response_age->publish_state(this->has_valid_response_ ? age / 1000.0f : NAN);
    if (online)
    {
      this->status_clear_warning();
      this->communication_timed_out_ = false;
    }
    else if (age > this->communication_timeout_ && !this->communication_timed_out_)
    {
      this->communication_timed_out_ = true;
      this->status_set_warning("No valid ComfoAir response");
      this->fan_levels_valid_ = false;
      this->status_payload_valid_ = false;
      this->time_delays_valid_ = false;
      this->analog_values_valid_ = false;
      this->bypass_position_ = 0xFF;
      this->frost_state_known_ = false;
      sensor::Sensor *measurements[] = {heat_recovery_efficiency,
                                        supply_air_efficiency,
                                        intake_fan_speed,
                                        exhaust_fan_speed,
                                        intake_fan_speed_rpm,
                                        exhaust_fan_speed_rpm,
                                        ventilation_level,
                                        outside_air_temperature,
                                        supply_air_temperature,
                                        return_air_temperature,
                                        exhaust_air_temperature,
                                        enthalpy_temperature,
                                        ewt_temperature,
                                        reheating_temperature,
                                        kitchen_hood_temperature,
                                        return_air_level,
                                        supply_air_level,
                                        bypass_factor,
                                        bypass_step,
                                        bypass_correction,
                                        bypass_open_hours,
                                        motor_current_bypass,
                                        motor_current_preheating,
                                        preheating_hours,
                                        level0_hours,
                                        level1_hours,
                                        level2_hours,
                                        level3_hours,
                                        frost_protection_hours,
                                        frost_protection_minutes,
                                        filter_hours,
                                        bypass_valve,
                                        bathroom_switch_on_delay_minutes,
                                        bathroom_switch_off_delay_minutes,
                                        l1_switch_off_delay_minutes,
                                        boost_ventilation_minutes,
                                        filter_warning_weeks,
                                        rf_high_time_short_minutes,
                                        rf_high_time_long_minutes,
                                        extractor_hood_switch_off_delay_minutes};
      for (auto *measurement : measurements)
        if (measurement != nullptr)
          measurement->publish_state(NAN);
      this->current_temperature = NAN;
      this->target_temperature = NAN;
      this->publish_state();
    }
  }

  void append_fault_bits_(std::string &out, uint8_t bits, const char *prefix, int start_num) const
  {
    for (int i = 0; i < 8; i++)
    {
      if (bits & (1u << i))
      {
        if (!out.empty())
          out += ", ";
        out += prefix;
        out += std::to_string(start_num + i);
      }
    }
  }

  void append_fault_ahigh_(std::string &out, uint8_t bits) const
  {
    for (int i = 0; i < 7; i++)
    {
      if (bits & (1u << i))
      {
        if (!out.empty())
          out += ", ";
        out += "A";
        out += std::to_string(9 + i);
      }
    }
    if (bits & 0x80)
    {
      if (!out.empty())
        out += ", ";
      out += "A0";
    }
  }

  void get_fan_status_()
  {
    if (intake_fan_speed != nullptr || exhaust_fan_speed != nullptr || intake_fan_speed_rpm != nullptr ||
        exhaust_fan_speed_rpm != nullptr)
    {
      ESP_LOGD(TAG, "getting fan status");
      write_command_(CMD_GET_FAN_STATUS, nullptr, 0);
    }
  }

  void get_valve_status_()
  {
    if (bypass_valve != nullptr || bypass_valve_open != nullptr || preheating_state != nullptr ||
        motor_current_bypass != nullptr || motor_current_preheating != nullptr || heat_recovery_efficiency != nullptr ||
        supply_air_efficiency != nullptr)
    {
      ESP_LOGD(TAG, "getting valve status");
      write_command_(CMD_GET_VALVE_STATUS, nullptr, 0);
    }
  }

  bool faults_needed_() const
  {
    return filter_status != nullptr || filter_status_full != nullptr || error_status != nullptr ||
           last_error != nullptr || second_last_error != nullptr || third_last_error != nullptr;
  }

  bool analog_values_needed_() const { return this->setting_selects_[SELECT_ANALOG_PRIORITY] != nullptr; }

  void get_inputs_()
  {
    if (l1_switch_input != nullptr || l2_switch_input != nullptr || bathroom_switch_input != nullptr ||
        kitchen_hood_switch_input != nullptr || external_filter_input != nullptr || heat_recovery_input != nullptr ||
        bathroom_switch_2_input != nullptr)
    {
      ESP_LOGD(TAG, "getting inputs");
      write_command_(CMD_GET_INPUTS, nullptr, 0);
    }
  }

  void get_analog_values_()
  {
    if (this->analog_values_needed_())
    {
      ESP_LOGD(TAG, "getting analog values");
      write_command_(CMD_GET_ANALOG_VALUES, nullptr, 0);
    }
  }

  // "<name> v<major>.<minor>[ b<build>]" from a version reply. The name is up
  // to ten characters, padded with spaces or zeros.
  static std::string version_text_(const uint8_t *p, uint8_t name_offset, bool has_build)
  {
    std::string name;
    for (uint8_t i = 0; i < 10; i++)
    {
      const char c = static_cast<char>(p[name_offset + i]);
      if (c == 0)
        break;
      name += (c >= 0x20 && c < 0x7F) ? c : '?';
    }
    // Collapse padding and drop a lone "v" the connector board puts at the
    // end of its name field ("CBC      v" -> "CBC").
    std::string compact;
    size_t start = 0;
    while (start < name.size())
    {
      const size_t end = std::min(name.find(' ', start), name.size());
      const std::string token = name.substr(start, end - start);
      if (!token.empty() && !(end == name.size() && (token == "v" || token == "V")))
        compact += (compact.empty() ? "" : " ") + token;
      start = end + 1;
    }
    name = compact;
    char buffer[24];
    if (has_build)
      snprintf(buffer, sizeof(buffer), "v%d.%02d b%d", p[0], p[1], p[2]);
    else
      snprintf(buffer, sizeof(buffer), "v%d.%02d", p[0], p[1]);
    return name.empty() ? std::string(buffer) : name + " " + buffer;
  }

  // Heat recovery efficiency from the temperature reply (0xD2).
  //   Exhaust side: (T3 return - T4 exhaust) / (T3 return - T1 outside)
  //   Supply side:  (T2 supply - T1 outside) / (T3 return - T1 outside)
  // The exhaust side is the better measure: the supply fan warms the supply
  // air and the supply sensor sits behind it. Both are unknown while the
  // bypass is open, frost protection runs, or indoor and outdoor are too close.
  void publish_efficiency_(const uint8_t *msg_data)
  {
    if (heat_recovery_efficiency == nullptr && supply_air_efficiency == nullptr)
      return;
    const uint8_t present = msg_data[5];
    const float outside = (float)msg_data[1] / 2.0f - 20.0f;
    const float supply = (float)msg_data[2] / 2.0f - 20.0f;
    const float ret = (float)msg_data[3] / 2.0f - 20.0f;
    const float exhaust = (float)msg_data[4] / 2.0f - 20.0f;
    const float delta = ret - outside;
    const bool bypass_known = this->bypass_position_ != 0xFF;
    const bool valid = (present & 0x05) == 0x05 && bypass_known && this->bypass_position_ == 0 &&
                       this->frost_state_known_ && !this->frost_active_ && delta >= this->efficiency_min_delta_;
    auto clamp = [](float value) { return std::max(0.0f, std::min(100.0f, value)); };
    if (heat_recovery_efficiency != nullptr)
    {
      heat_recovery_efficiency->publish_state(valid && (present & 0x08) ? clamp((ret - exhaust) / delta * 100.0f)
                                                                        : NAN);
    }
    if (supply_air_efficiency != nullptr)
    {
      supply_air_efficiency->publish_state(valid && (present & 0x02) ? clamp((supply - outside) / delta * 100.0f)
                                                                     : NAN);
    }
  }

  void get_error_status_()
  {
    if (this->faults_needed_())
    {
      ESP_LOGD(TAG, "getting error status");
      write_command_(CMD_GET_FAULTS, nullptr, 0);
    }
  }

  void get_bypass_control_status_()
  {
    if (bypass_factor != nullptr || bypass_step != nullptr || bypass_correction != nullptr || summer_mode != nullptr)
    {
      ESP_LOGD(TAG, "getting bypass control");
      write_command_(CMD_GET_BYPASS_CONTROL_STATUS, nullptr, 0);
    }
  }

  void get_sensor_data_()
  {
    if (enthalpy_temperature != nullptr)
    {
      ESP_LOGD(TAG, "getting sensor data");
      write_command_(CMD_GET_SENSOR_DATA, nullptr, 0);
    }
  }

  void get_ventilation_level_()
  {
    ESP_LOGD(TAG, "getting ventilation level");
    write_command_(CMD_GET_VENTILATION_LEVEL, nullptr, 0);
  }

  void get_temperatures_()
  {
    ESP_LOGD(TAG, "getting temperatures");
    if (write_command_(CMD_GET_TEMPERATURES, nullptr, 0))
      this->temperatures_polled_at_ = millis() | 1; // 0 means not polled yet
  }

  void get_operation_hours_()
  {
    ESP_LOGD(TAG, "getting operation hours");
    write_command_(CMD_GET_OPERATION_HOURS, nullptr, 0);
  }

  void get_preheating_status_()
  {
    ESP_LOGD(TAG, "getting preheating status");
    write_command_(CMD_GET_PREHEATING_STATUS, nullptr, 0);
  }

  void get_time_delay_()
  {
    ESP_LOGD(TAG, "getting time delay");
    write_command_(CMD_GET_TIME_DELAY, nullptr, 0);
  }

  void publish_size_entities_(uint8_t raw_size);
  const char *unit_size_text_label_(uint8_t raw_size) const;
  const char *unit_size_option_label_(uint8_t raw_size) const;

  enum class BusOwner : uint8_t
  {
    IDLE = 0,
    ESP = 1,
    PROXY = 2,
  };

  static const uint32_t BUS_TRANSACTION_TIMEOUT_MS = 500;
  static const uint32_t DISPLAY_QUIET_MS = 250;
  // Pause of a wall panel without a proxy (see send_window_open_).
  static const uint32_t PANEL_PAUSE_START_MS = 10;
  static const uint32_t PANEL_PAUSE_END_MS = 90;
  static const uint32_t PANEL_SILENT_MS = 1000;
  static const uint8_t MAX_QUEUED_COMMANDS = 4;
  static const uint8_t MAX_QUEUED_COMMAND_DATA = CMD_SET_ANALOG_VALUES_LENGTH;
  static const uint32_t QUEUED_COMMAND_TIMEOUT_MS = 5000;
  // Without a proxy, wait this long after a control command before the next
  // write: the unit dropped a level command sent right after new fan levels.
  static const uint32_t CONTROL_GAP_MS = 500;
  uint32_t control_gap_ms_{CONTROL_GAP_MS};
  static const uint8_t LEVEL_RETRIES = 3;
  // The unit can take more than a second to show a new level or new fan
  // levels; an earlier reply still shows the old values.
  static const uint32_t LEVEL_CONFIRM_MIN_MS = 1500;
  // Readbacks of the level after a write that got no reply.
  static const uint8_t LEVEL_REPOLLS = 3;
  static const uint32_t LEVEL_REPOLL_MS = 1000;
  static const uint32_t TEMPERATURE_POLL_MS = 10000;
  static const uint32_t LEVEL_CONFIRM_TIMEOUT_MS = 15000;

  struct QueuedCommand
  {
    uint8_t command;
    uint8_t length;
    uint8_t data[MAX_QUEUED_COMMAND_DATA];
    uint32_t queued_at;
  };

  // Control commands (level, temperature, resets, fan levels, unit size) must
  // not get lost while the display owns the bus. Send them now when possible,
  // or queue them for loop(). Returns false when the command is rejected.
  bool send_control_command_(uint8_t command, const uint8_t *data, uint8_t length)
  {
    if (this->queued_command_count_ == 0 && !this->in_display_quiet_window_() && !this->in_control_gap_() &&
        this->send_window_open_() && this->write_control_(command, data, length))
      return true;
    if (length > MAX_QUEUED_COMMAND_DATA)
      return false;
    for (uint8_t i = 0; i < this->queued_command_count_; i++)
    {
      QueuedCommand &queued = this->queued_commands_[i];
      if (queued.command != command)
        continue;
      // A newer value replaces a queued one. Filter and error reset share the
      // command, so a reset only replaces an identical reset.
      const bool same_payload = queued.length == length && memcmp(queued.data, data, length) == 0;
      if (command != CMD_RESET_AND_SELF_TEST || same_payload)
      {
        queued.length = length;
        memcpy(queued.data, data, length);
        queued.queued_at = millis();
        ESP_LOGD(TAG, "Unit bus busy, replaced queued command 0x%02X", command);
        return true;
      }
    }
    if (this->queued_command_count_ >= MAX_QUEUED_COMMANDS)
    {
      ESP_LOGW(TAG, "Unit bus busy and command queue full, rejecting command 0x%02X", command);
      return false;
    }
    QueuedCommand &queued = this->queued_commands_[this->queued_command_count_++];
    queued.command = command;
    queued.length = length;
    memcpy(queued.data, data, length);
    queued.queued_at = millis();
    ESP_LOGD(TAG, "Unit bus busy, queued command 0x%02X", command);
    return true;
  }

  bool write_control_(uint8_t command, const uint8_t *data, uint8_t length)
  {
    if (!this->write_command_(command, data, length))
      return false;
    if (!this->has_proxy_uart_)
    {
      this->last_control_write_ = millis();
      this->control_gap_active_ = true;
    }
    if (command == CMD_SET_LEVEL)
      this->level_written_at_ = millis();
    if (command == CMD_SET_VENTILATION_LEVEL && length == sizeof(this->fan_levels_expected_))
    {
      // A resend (also one that waited in the queue) keeps the retry count.
      const bool resend = this->fan_levels_check_ && memcmp(this->fan_levels_expected_, data, length) == 0;
      memcpy(this->fan_levels_expected_, data, length);
      this->fan_levels_written_at_ = millis();
      if (!resend)
        this->fan_levels_retries_ = LEVEL_RETRIES;
      this->fan_levels_check_ = true;
    }
    return true;
  }

  // Compare a level reply with the fan levels last written. Resend them a few
  // times if the unit did not take them (a command can get lost on the line).
  // Returns true when the levels were sent again.
  bool check_written_fan_levels_(const uint8_t *msg_data)
  {
    if (!this->fan_levels_check_)
      return false;
    for (uint8_t i = 0; i < this->queued_command_count_; i++)
    {
      if (this->queued_commands_[i].command == CMD_SET_VENTILATION_LEVEL)
        return false; // Not sent yet.
    }
    static const uint8_t indexes[] = {0, 1, 2, 3, 4, 5, 10, 11};
    bool match = true;
    for (uint8_t i = 0; i < 8; i++)
      match &= msg_data[indexes[i]] == this->fan_levels_expected_[i];
    const uint32_t age = millis() - this->fan_levels_written_at_;
    if (match || age > LEVEL_CONFIRM_TIMEOUT_MS)
    {
      this->fan_levels_check_ = false;
      return false;
    }
    if (age < LEVEL_CONFIRM_MIN_MS)
      return false;
    if (this->fan_levels_retries_ == 0)
    {
      ESP_LOGW(TAG, "Unit did not take the new fan levels");
      this->fan_levels_check_ = false;
      return false;
    }
    this->fan_levels_retries_--;
    ESP_LOGW(TAG, "Unit reports other fan levels than written, sending them again");
    if (!send_control_command_(CMD_SET_VENTILATION_LEVEL, this->fan_levels_expected_,
                               sizeof(this->fan_levels_expected_)))
      return false;
    this->refresh_level_ = true;
    return true;
  }

  // Without a proxy nothing tells when the unit is done with a command, so
  // keep a short pause after each control command.
  bool in_control_gap_()
  {
    if (this->control_gap_active_ && (millis() - this->last_control_write_) >= this->control_gap_ms_)
      this->control_gap_active_ = false;
    // A control command also waits for the reply to a running poll.
    const bool reply_pending = !this->has_proxy_uart_ && this->control_gap_ms_ != 0 && this->expected_reply_ != 0 &&
                               (millis() - this->last_write_at_) < BUS_TRANSACTION_TIMEOUT_MS;
    return this->control_gap_active_ || reply_pending;
  }

  // Without a proxy a wall panel shares the line and polls the unit every
  // 200 ms. Its next poll comes about 165 ms after the unit's reply, so the ESP
  // sends one frame right after that reply (after the panel's ACK) and waits
  // for the next pause otherwise. A panel that stays silent for a second is
  // taken as absent and the ESP sends at once.
  bool send_window_open_() const
  {
    if (this->has_proxy_uart_ || this->panel_reply_at_ == 0)
      return true;
    const uint32_t age = millis() - this->panel_reply_at_;
    if (age >= PANEL_SILENT_MS)
      return true;
    return !this->panel_pause_used_ && age >= PANEL_PAUSE_START_MS && age <= PANEL_PAUSE_END_MS;
  }

  // Stay quiet briefly after a frame is mirrored, so ESP commands do not land
  // between the unit's ACK and its reply, or before the display's ACK. The
  // display's ACK ends the window (see forward_display_ack_).
  bool in_display_quiet_window_() const
  {
    return this->has_proxy_uart_ && this->last_display_frame_ != 0 &&
           (millis() - this->last_display_frame_) < DISPLAY_QUIET_MS;
  }

  // Send the oldest queued command when the bus is free, one per transaction.
  void flush_queued_commands_()
  {
    while (this->queued_command_count_ != 0)
    {
      const QueuedCommand &next = this->queued_commands_[0];
      const bool expired = (millis() - next.queued_at) > QUEUED_COMMAND_TIMEOUT_MS;
      if (expired)
        ESP_LOGW(TAG, "Unit bus busy for too long, dropping command 0x%02X", next.command);
      else if (this->in_display_quiet_window_() || this->in_control_gap_() || !this->send_window_open_() ||
               !this->write_control_(next.command, next.data, next.length))
        return;
      this->queued_command_count_--;
      memmove(&this->queued_commands_[0], &this->queued_commands_[1],
              this->queued_command_count_ * sizeof(QueuedCommand));
      if (!expired)
        return;
    }
  }

  bool try_acquire_bus_(BusOwner who)
  {
    if (!this->has_proxy_uart_)
      return true;
    if (this->bus_owner_ != BusOwner::IDLE || this->caRxIdx_u8 != 0)
      return false;
    this->bus_owner_ = who;
    this->bus_busy_since_ = millis();
    return true;
  }

  static uint8_t response_for_command_(uint8_t command)
  {
    switch (command)
    {
    case CMD_GET_BOOTLOADER_VERSION:
    case CMD_GET_FIRMWARE_VERSION:
    case CMD_GET_CONNECTOR_BOARD_VERSION:
    case CMD_GET_INPUTS:
    case CMD_GET_FAN_STATUS:
    case CMD_GET_VALVE_STATUS:
    case CMD_GET_TEMPERATURE_STATUS:
    case CMD_GET_BUTTON_STATUS:
    case CMD_GET_ANALOG_INPUTS:
    case CMD_GET_SENSOR_DATA:
    case CMD_GET_ANALOG_VALUES:
    case CMD_GET_TIME_DELAY:
    case CMD_GET_VENTILATION_LEVEL:
    case CMD_GET_TEMPERATURES:
    case CMD_GET_STATUS:
    case CMD_GET_FAULTS:
    case CMD_GET_OPERATION_HOURS:
    case CMD_GET_BYPASS_CONTROL_STATUS:
    case CMD_GET_PREHEATING_STATUS:
    case CMD_GET_RF_STATUS:
    case CMD_GET_LAST_8_TIMES_PREHEATING:
    case CMD_GET_DATA:
    case CMD_GET_CC_EASE_PARAMETERS:
    case CMD_GET_RF_COMMAND:
      return command + 1;
    default:
      return 0;
    }
  }

  void release_bus_()
  {
    this->bus_owner_ = BusOwner::IDLE;
    this->expected_reply_ = 0;
  }

  void send_ack_to_(uart::UARTDevice &dst)
  {
    dst.write_byte(COMMAND_PREFIX);
    dst.write_byte(COMMAND_HEAD_ACK);
    dst.flush();
  }

  // The display ACKs the unit's reply, so its transaction is complete. A display
  // polls again at once, so do not keep the quiet window open after this.
  void forward_display_ack_()
  {
    this->send_ack_to_(*this);
    this->last_display_frame_ = 0;
  }

  void flush_pending_proxy_command_()
  {
    if (!this->proxy_msg_pending_)
      return;
    if (this->proxy_pending_is_ack_)
    {
      if (this->bus_owner_ != BusOwner::IDLE || this->caRxIdx_u8 != 0)
        return;
      this->forward_display_ack_();
      this->proxy_msg_pending_ = false;
      return;
    }
    if (!this->try_acquire_bus_(BusOwner::PROXY))
      return;
    this->expected_reply_ = response_for_command_(this->pending_proxy_msg_[1]);
    this->txMessageTo_(*this, this->pending_proxy_msg_);
    this->proxy_msg_pending_ = false;
  }

  void service_rx_(uart::UARTDevice &src, uint8_t *buf, uint8_t *idx, bool from_display)
  {
    while (src.available() != 0)
    {
      if (from_display && this->proxy_msg_pending_)
        break;
      uint8_t rx_byte_u8;
      src.read_byte(&rx_byte_u8);
      if (!from_display)
        this->last_unit_rx_ = millis();
      switch (this->checkRx_(buf, idx, rx_byte_u8))
      {
      case RX_STATUS_RECEIVED_ACK:
        if (from_display)
        {
          if (this->bus_owner_ == BusOwner::IDLE && this->caRxIdx_u8 == 0)
            this->forward_display_ack_();
          else
          {
            this->proxy_pending_is_ack_ = true;
            this->proxy_msg_pending_ = true;
          }
        }
        else
        {
          if (this->has_proxy_uart_ && this->bus_owner_ != BusOwner::ESP)
          {
            this->send_ack_to_(this->uart_proxy_);
            this->last_display_frame_ = millis();
          }
          // Read requests complete on their reply, not on an intermediate ACK.
          if (this->expected_reply_ == 0)
          {
            this->release_bus_();
            this->flush_pending_proxy_command_();
          }
        }
        break;
      case RX_STATUS_RECEIVED_MESSAGE:
        if (from_display)
        {
          memcpy(this->pending_proxy_msg_, buf, MAX_MESSAGE_SIZE);
          this->proxy_pending_is_ack_ = false;
          // A queued control command goes first. Otherwise a display that polls
          // without a pause keeps the bus until the command expires.
          this->flush_queued_commands_();
          if (this->try_acquire_bus_(BusOwner::PROXY))
          {
            this->expected_reply_ = response_for_command_(this->pending_proxy_msg_[1]);
            this->txMessageTo_(*this, this->pending_proxy_msg_);
            this->proxy_msg_pending_ = false;
          }
          else
          {
            this->proxy_msg_pending_ = true;
          }
        }
        else
        {
          if (this->bus_owner_ == BusOwner::ESP || !this->has_proxy_uart_)
            this->txACK_();
          if (!this->has_proxy_uart_ && (this->expected_reply_ == 0 || buf[1] != this->expected_reply_))
          {
            // A reply to the wall panel: the line is free until its next poll.
            this->panel_reply_at_ = millis();
            this->panel_pause_used_ = false;
          }
          ESP_LOGV(TAG, "RX 0x%02X, %u data bytes%s", buf[1], buf[2],
                   this->expected_reply_ != 0 && buf[1] != this->expected_reply_ ? " (not the reply awaited)" : "");
          this->parseRxMessage_(buf);
          if (this->has_proxy_uart_ && this->bus_owner_ != BusOwner::ESP)
          {
            this->txMessageTo_(this->uart_proxy_, buf);
            this->last_display_frame_ = millis();
          }
          if (this->expected_reply_ == 0 || buf[1] == this->expected_reply_)
          {
            this->release_bus_();
            this->flush_pending_proxy_command_();
          }
        }
        break;
      case RX_STATUS_RECEIVED_INVALID_MESSAGE:
        if (!from_display)
        {
          ESP_LOGW(TAG, "RX: Invalid message (checksum, length or payload limit; from CA350).");
          this->release_bus_();
          this->flush_pending_proxy_command_();
        }
        break;
      default:
        break;
      }
    }
  }

  uint8_t caRxBuffer_au8[MAX_MESSAGE_SIZE]{};
  uint8_t caRxIdx_u8 = 0;
  uint8_t proxy_rx_buffer_[MAX_MESSAGE_SIZE]{};
  uint8_t proxy_rx_idx_{0};
  uint8_t pending_proxy_msg_[MAX_MESSAGE_SIZE]{};
  bool proxy_msg_pending_{false};
  bool proxy_pending_is_ack_{false};
  bool has_proxy_uart_{false};
  bool last_command_sent_{true};
  BusOwner bus_owner_{BusOwner::IDLE};
  uint8_t expected_reply_{0};
  uint32_t bus_busy_since_{0};
  uint32_t last_unit_rx_{0};
  uint32_t last_display_frame_{0};
  // Last unit reply to a wall panel without a proxy, and whether the ESP
  // already sent in the pause after it.
  uint32_t panel_reply_at_{0};
  // RS232 mode from the last reply 0x9C (-1: none seen).
  int rs232_mode_{-1};
  bool panel_pause_used_{false};
  bool update_deferred_{false};
  QueuedCommand queued_commands_[MAX_QUEUED_COMMANDS]{};
  uint8_t queued_command_count_{0};
  uint32_t last_control_write_{0};
  bool control_gap_active_{false};
  // Level requested by set_level_ and not yet confirmed (-1: none).
  int requested_level_{-1};
  // Level waiting for a fan level write to be confirmed (-1: none).
  int held_level_{-1};
  // A level readback after a write has not been answered yet.
  bool level_reply_wanted_{false};
  uint8_t level_repolls_{0};
  uint32_t level_polled_at_{0};
  uint8_t level_retries_{0};
  uint32_t level_written_at_{0};
  uint32_t last_write_at_{0};
  // Fan levels last written with 0xCF and not yet confirmed.
  uint8_t fan_levels_expected_[CMD_SET_VENTILATION_LEVEL_LENGTH]{};
  bool fan_levels_check_{false};
  uint8_t fan_levels_retries_{0};
  uint32_t fan_levels_written_at_{0};
  // Last data of each reply that is not decoded, to log only changes.
  struct UndecodedReply
  {
    uint8_t command;
    uint32_t hash;
  };
  static const uint8_t MAX_UNDECODED_REPLIES = 16;
  UndecodedReply undecoded_replies_[MAX_UNDECODED_REPLIES]{};
  uint8_t undecoded_reply_count_{0};
  uart::UARTDevice uart_proxy_;
  int8_t update_counter_{-10};
  bool refresh_level_{false};
  bool refresh_temperatures_{false};
  uint32_t temperatures_polled_at_{0};
  bool refresh_status_{false};
  bool refresh_time_delay_{false};
  bool refresh_analog_{false};
  bool refresh_faults_{false};
  uint8_t time_delays_[CMD_SET_TIME_DELAY_LENGTH]{};
  bool time_delays_valid_{false};
  uint8_t analog_values_[CMD_SET_ANALOG_VALUES_LENGTH]{};
  bool analog_values_valid_{false};
  uint8_t bypass_position_{0xFF}; // 0xFF until the first valve reply
  bool frost_active_{false};
  bool frost_state_known_{false};
  float efficiency_min_delta_{5.0f};
  ComfoAirSettingNumber *time_delay_numbers_[SETTING_TIME_DELAY_COUNT]{};
  ComfoAirSettingNumber *comfort_temperature_number_{nullptr};
  ComfoAirOptionSwitch *option_switches_[OPTION_SETTING_COUNT]{};
  ComfoAirSettingSelect *setting_selects_[SELECT_SETTING_COUNT]{};
  ComfoAirActionButton *self_test_button_{nullptr};
  ComfoAirActionButton *settings_reset_button_{nullptr};
  uint8_t fan_levels_[CMD_SET_VENTILATION_LEVEL_LENGTH]{};
  bool fan_levels_valid_{false};
  uint32_t started_at_{0};
  uint32_t last_valid_response_{0};
  uint32_t last_health_check_{0};
  bool bootloader_version_received_{false};
  bool firmware_version_received_{false};
  bool connector_board_version_received_{false};
  uint32_t communication_timeout_{90000};
  bool climate_use_supply_air_{false};
  const char *absent_fan_mode_name_{nullptr};
  bool climate_off_mode_{false};
  bool climate_auto_fan_mode_{true};
  // Last nonzero absent level per fan: exhaust, supply.
  uint8_t absent_restore_[2]{15, 15};
  bool has_valid_response_{false};
  bool communication_timed_out_{false};
  uint8_t status_payload_[8]{0};
  bool status_payload_valid_{false};
  uint8_t current_unit_size_{0};
  ComfoAirSizeSelect *size_select_{nullptr};

  uint8_t bootloader_version_[13]{0};
  uint8_t firmware_version_[13]{0};
  uint8_t connector_board_version_[14]{0};

public:
  binary_sensor::BinarySensor *connected{nullptr};
  sensor::Sensor *response_age{nullptr};
  text_sensor::TextSensor *type{nullptr};
  text_sensor::TextSensor *size{nullptr};
  text_sensor::TextSensor *filter_status{nullptr};
  text_sensor::TextSensor *error_status{nullptr};
  binary_sensor::BinarySensor *filter_status_full{nullptr};
  text_sensor::TextSensor *frost_protection_level{nullptr};
  text_sensor::TextSensor *preheating_valve{nullptr};
  sensor::Sensor *intake_fan_speed{nullptr};
  sensor::Sensor *exhaust_fan_speed{nullptr};
  sensor::Sensor *intake_fan_speed_rpm{nullptr};
  sensor::Sensor *exhaust_fan_speed_rpm{nullptr};
  sensor::Sensor *ventilation_level{nullptr};
  sensor::Sensor *outside_air_temperature{nullptr};
  sensor::Sensor *supply_air_temperature{nullptr};
  sensor::Sensor *return_air_temperature{nullptr};
  sensor::Sensor *exhaust_air_temperature{nullptr};
  sensor::Sensor *enthalpy_temperature{nullptr};
  sensor::Sensor *ewt_temperature{nullptr};
  sensor::Sensor *reheating_temperature{nullptr};
  sensor::Sensor *kitchen_hood_temperature{nullptr};
  sensor::Sensor *return_air_level{nullptr};
  sensor::Sensor *supply_air_level{nullptr};
  sensor::Sensor *bypass_factor{nullptr};
  sensor::Sensor *bypass_step{nullptr};
  sensor::Sensor *bypass_correction{nullptr};
  sensor::Sensor *bypass_open_hours{nullptr};
  sensor::Sensor *motor_current_bypass{nullptr};
  sensor::Sensor *motor_current_preheating{nullptr};
  sensor::Sensor *preheating_hours{nullptr};
  sensor::Sensor *level0_hours{nullptr};
  sensor::Sensor *level1_hours{nullptr};
  sensor::Sensor *level2_hours{nullptr};
  sensor::Sensor *level3_hours{nullptr};
  binary_sensor::BinarySensor *frost_protection_active{nullptr};
  sensor::Sensor *frost_protection_hours{nullptr};
  sensor::Sensor *frost_protection_minutes{nullptr};
  sensor::Sensor *filter_hours{nullptr};
  sensor::Sensor *bypass_valve{nullptr};
  binary_sensor::BinarySensor *bypass_present{nullptr};
  binary_sensor::BinarySensor *enthalpy_present{nullptr};
  binary_sensor::BinarySensor *ewt_present{nullptr};
  binary_sensor::BinarySensor *preheating_present{nullptr};
  binary_sensor::BinarySensor *options_present{nullptr};
  binary_sensor::BinarySensor *fireplace_present{nullptr};
  binary_sensor::BinarySensor *kitchen_hood_present{nullptr};
  binary_sensor::BinarySensor *postheating_present{nullptr};
  binary_sensor::BinarySensor *postheating_pwm_mode_present{nullptr};
  binary_sensor::BinarySensor *bypass_valve_open{nullptr};
  binary_sensor::BinarySensor *preheating_state{nullptr};
  binary_sensor::BinarySensor *preheating_active{nullptr};
  binary_sensor::BinarySensor *summer_mode{nullptr};
  binary_sensor::BinarySensor *supply_fan_active{nullptr};
  binary_sensor::BinarySensor *p10_active{nullptr};
  binary_sensor::BinarySensor *p11_active{nullptr};
  binary_sensor::BinarySensor *p12_active{nullptr};
  binary_sensor::BinarySensor *p13_active{nullptr};
  binary_sensor::BinarySensor *p14_active{nullptr};
  binary_sensor::BinarySensor *p15_active{nullptr};
  binary_sensor::BinarySensor *p16_active{nullptr};
  binary_sensor::BinarySensor *p17_active{nullptr};
  binary_sensor::BinarySensor *p18_active{nullptr};
  binary_sensor::BinarySensor *p19_active{nullptr};
  binary_sensor::BinarySensor *p90_active{nullptr};
  binary_sensor::BinarySensor *p91_active{nullptr};
  binary_sensor::BinarySensor *p92_active{nullptr};
  binary_sensor::BinarySensor *p93_active{nullptr};
  binary_sensor::BinarySensor *p94_active{nullptr};
  binary_sensor::BinarySensor *p95_active{nullptr};
  binary_sensor::BinarySensor *p96_active{nullptr};
  binary_sensor::BinarySensor *p97_active{nullptr};
  sensor::Sensor *bathroom_switch_on_delay_minutes{nullptr};
  sensor::Sensor *bathroom_switch_off_delay_minutes{nullptr};
  sensor::Sensor *l1_switch_off_delay_minutes{nullptr};
  sensor::Sensor *boost_ventilation_minutes{nullptr};
  sensor::Sensor *filter_warning_weeks{nullptr};
  sensor::Sensor *rf_high_time_short_minutes{nullptr};
  sensor::Sensor *rf_high_time_long_minutes{nullptr};
  sensor::Sensor *extractor_hood_switch_off_delay_minutes{nullptr};
  ComfoAirNumber *return_air_level_absent{nullptr};
  ComfoAirNumber *return_air_level_low{nullptr};
  ComfoAirNumber *return_air_level_medium{nullptr};
  ComfoAirNumber *return_air_level_high{nullptr};
  ComfoAirNumber *supply_air_level_absent{nullptr};
  ComfoAirNumber *supply_air_level_low{nullptr};
  ComfoAirNumber *supply_air_level_medium{nullptr};
  ComfoAirNumber *supply_air_level_high{nullptr};
  ComfoAirSyncButton *sync_button_{nullptr};
  ComfoAirFilterResetButton *filter_reset_button_{nullptr};
  ComfoAirErrorResetButton *error_reset_button_{nullptr};
  text_sensor::TextSensor *bootloader_version{nullptr};
  text_sensor::TextSensor *firmware_version{nullptr};
  text_sensor::TextSensor *connector_board_version{nullptr};
  text_sensor::TextSensor *cc_ease_version{nullptr};
  text_sensor::TextSensor *last_error{nullptr};
  text_sensor::TextSensor *second_last_error{nullptr};
  text_sensor::TextSensor *third_last_error{nullptr};
  sensor::Sensor *heat_recovery_efficiency{nullptr};
  sensor::Sensor *supply_air_efficiency{nullptr};
  binary_sensor::BinarySensor *l1_switch_input{nullptr};
  binary_sensor::BinarySensor *l2_switch_input{nullptr};
  binary_sensor::BinarySensor *bathroom_switch_input{nullptr};
  binary_sensor::BinarySensor *kitchen_hood_switch_input{nullptr};
  binary_sensor::BinarySensor *external_filter_input{nullptr};
  binary_sensor::BinarySensor *heat_recovery_input{nullptr};
  binary_sensor::BinarySensor *bathroom_switch_2_input{nullptr};

  // public functions

  void set_bootloader_version(text_sensor::TextSensor *value) { this->bootloader_version = value; }
  void set_firmware_version(text_sensor::TextSensor *value) { this->firmware_version = value; }
  void set_connector_board_version(text_sensor::TextSensor *value) { this->connector_board_version = value; }
  void set_cc_ease_version(text_sensor::TextSensor *value) { this->cc_ease_version = value; }
  void set_last_error(text_sensor::TextSensor *value) { this->last_error = value; }
  void set_second_last_error(text_sensor::TextSensor *value) { this->second_last_error = value; }
  void set_third_last_error(text_sensor::TextSensor *value) { this->third_last_error = value; }
  void set_heat_recovery_efficiency(sensor::Sensor *value) { this->heat_recovery_efficiency = value; }
  void set_supply_air_efficiency(sensor::Sensor *value) { this->supply_air_efficiency = value; }
  void set_l1_switch_input(binary_sensor::BinarySensor *value) { this->l1_switch_input = value; }
  void set_l2_switch_input(binary_sensor::BinarySensor *value) { this->l2_switch_input = value; }
  void set_bathroom_switch_input(binary_sensor::BinarySensor *value) { this->bathroom_switch_input = value; }
  void set_kitchen_hood_switch_input(binary_sensor::BinarySensor *value) { this->kitchen_hood_switch_input = value; }
  void set_external_filter_input(binary_sensor::BinarySensor *value) { this->external_filter_input = value; }
  void set_heat_recovery_input(binary_sensor::BinarySensor *value) { this->heat_recovery_input = value; }
  void set_bathroom_switch_2_input(binary_sensor::BinarySensor *value) { this->bathroom_switch_2_input = value; }

  void set_time_delay_number_(uint8_t setting, ComfoAirSettingNumber *number)
  {
    this->time_delay_numbers_[setting] = number;
    number->set_parent(this);
    number->set_setting(setting);
  }
  void set_bathroom_switch_on_delay(ComfoAirSettingNumber *n)
  {
    this->set_time_delay_number_(SETTING_BATHROOM_SWITCH_ON_DELAY, n);
  }
  void set_bathroom_switch_off_delay(ComfoAirSettingNumber *n)
  {
    this->set_time_delay_number_(SETTING_BATHROOM_SWITCH_OFF_DELAY, n);
  }
  void set_l1_switch_off_delay(ComfoAirSettingNumber *n)
  {
    this->set_time_delay_number_(SETTING_L1_SWITCH_OFF_DELAY, n);
  }
  void set_boost_ventilation_time(ComfoAirSettingNumber *n)
  {
    this->set_time_delay_number_(SETTING_BOOST_VENTILATION_TIME, n);
  }
  void set_filter_warning_interval(ComfoAirSettingNumber *n)
  {
    this->set_time_delay_number_(SETTING_FILTER_WARNING_INTERVAL, n);
  }
  void set_rf_high_time_short(ComfoAirSettingNumber *n) { this->set_time_delay_number_(SETTING_RF_HIGH_TIME_SHORT, n); }
  void set_rf_high_time_long(ComfoAirSettingNumber *n) { this->set_time_delay_number_(SETTING_RF_HIGH_TIME_LONG, n); }
  void set_extractor_hood_switch_off_delay(ComfoAirSettingNumber *n)
  {
    this->set_time_delay_number_(SETTING_EXTRACTOR_HOOD_SWITCH_OFF_DELAY, n);
  }
  void set_comfort_temperature_number(ComfoAirSettingNumber *n)
  {
    this->comfort_temperature_number_ = n;
    n->set_parent(this);
    n->set_setting(SETTING_COMFORT_TEMPERATURE);
  }

  void set_option_switch_(uint8_t option, ComfoAirOptionSwitch *sw)
  {
    this->option_switches_[option] = sw;
    sw->set_parent(this);
    sw->set_option(option);
  }
  void set_preheating_installed(ComfoAirOptionSwitch *sw) { this->set_option_switch_(OPTION_PREHEATING, sw); }
  void set_bypass_installed(ComfoAirOptionSwitch *sw) { this->set_option_switch_(OPTION_BYPASS, sw); }
  void set_fireplace_installed(ComfoAirOptionSwitch *sw) { this->set_option_switch_(OPTION_FIREPLACE, sw); }
  void set_kitchen_hood_installed(ComfoAirOptionSwitch *sw) { this->set_option_switch_(OPTION_KITCHEN_HOOD, sw); }
  void set_postheating_installed(ComfoAirOptionSwitch *sw) { this->set_option_switch_(OPTION_POSTHEATING, sw); }
  void set_postheating_pwm_mode(ComfoAirOptionSwitch *sw) { this->set_option_switch_(OPTION_POSTHEATING_PWM, sw); }

  void set_setting_select_entity_(uint8_t setting, ComfoAirSettingSelect *sel)
  {
    this->setting_selects_[setting] = sel;
    sel->set_parent(this);
    sel->set_setting(setting);
  }
  void set_type_select(ComfoAirSettingSelect *sel) { this->set_setting_select_entity_(SELECT_UNIT_TYPE, sel); }
  void set_enthalpy_select(ComfoAirSettingSelect *sel) { this->set_setting_select_entity_(SELECT_ENTHALPY, sel); }
  void set_ewt_select(ComfoAirSettingSelect *sel) { this->set_setting_select_entity_(SELECT_EWT, sel); }
  void set_priority_select(ComfoAirSettingSelect *sel)
  {
    this->set_setting_select_entity_(SELECT_ANALOG_PRIORITY, sel);
  }

  void set_self_test(ComfoAirActionButton *button)
  {
    this->self_test_button_ = button;
    button->set_parent(this);
    button->set_action(ACTION_SELF_TEST);
  }
  void set_settings_reset(ComfoAirActionButton *button)
  {
    this->settings_reset_button_ = button;
    button->set_parent(this);
    button->set_action(ACTION_RESET_SETTINGS);
  }

  void set_type(text_sensor::TextSensor *type) { this->type = type; };
  void set_size(text_sensor::TextSensor *size) { this->size = size; };
  void set_intake_fan_speed(sensor::Sensor *intake_fan_speed) { this->intake_fan_speed = intake_fan_speed; };
  void set_exhaust_fan_speed(sensor::Sensor *exhaust_fan_speed) { this->exhaust_fan_speed = exhaust_fan_speed; };
  void set_intake_fan_speed_rpm(sensor::Sensor *intake_fan_speed_rpm)
  {
    this->intake_fan_speed_rpm = intake_fan_speed_rpm;
    this->intake_fan_speed_rpm->set_accuracy_decimals(0);
  };
  void set_exhaust_fan_speed_rpm(sensor::Sensor *exhaust_fan_speed_rpm)
  {
    this->exhaust_fan_speed_rpm = exhaust_fan_speed_rpm;
    this->exhaust_fan_speed_rpm->set_accuracy_decimals(0);
  };
  void set_ventilation_level(sensor::Sensor *ventilation_level) { this->ventilation_level = ventilation_level; };
  void set_bypass_valve(sensor::Sensor *bypass_valve) { this->bypass_valve = bypass_valve; };
  void set_bypass_present(binary_sensor::BinarySensor *bypass_present) { this->bypass_present = bypass_present; };
  void set_enthalpy_present(binary_sensor::BinarySensor *enthalpy_present)
  {
    this->enthalpy_present = enthalpy_present;
  };
  void set_ewt_present(binary_sensor::BinarySensor *ewt_present) { this->ewt_present = ewt_present; };
  void set_preheating_present(binary_sensor::BinarySensor *preheating_present)
  {
    this->preheating_present = preheating_present;
  };
  void set_options_present(binary_sensor::BinarySensor *options_present) { this->options_present = options_present; };
  void set_fireplace_present(binary_sensor::BinarySensor *fireplace_present)
  {
    this->fireplace_present = fireplace_present;
  };
  void set_kitchen_hood_present(binary_sensor::BinarySensor *kitchen_hood_present)
  {
    this->kitchen_hood_present = kitchen_hood_present;
  };
  void set_postheating_present(binary_sensor::BinarySensor *postheating_present)
  {
    this->postheating_present = postheating_present;
  };
  void set_postheating_pwm_mode_present(binary_sensor::BinarySensor *postheating_pwm_mode_present)
  {
    this->postheating_pwm_mode_present = postheating_pwm_mode_present;
  };
  void set_bypass_valve_open(binary_sensor::BinarySensor *bypass_valve_open)
  {
    this->bypass_valve_open = bypass_valve_open;
  };
  void set_preheating_state(binary_sensor::BinarySensor *preheating_state)
  {
    this->preheating_state = preheating_state;
  };
  void set_preheating_active(binary_sensor::BinarySensor *preheating_active)
  {
    this->preheating_active = preheating_active;
  };
  void set_outside_air_temperature(sensor::Sensor *outside_air_temperature)
  {
    this->outside_air_temperature = outside_air_temperature;
  };
  void set_supply_air_temperature(sensor::Sensor *supply_air_temperature)
  {
    this->supply_air_temperature = supply_air_temperature;
  };
  void set_return_air_temperature(sensor::Sensor *return_air_temperature)
  {
    this->return_air_temperature = return_air_temperature;
  };
  void set_exhaust_air_temperature(sensor::Sensor *exhaust_air_temperature)
  {
    this->exhaust_air_temperature = exhaust_air_temperature;
  };
  void set_enthalpy_temperature(sensor::Sensor *enthalpy_temperature)
  {
    this->enthalpy_temperature = enthalpy_temperature;
  };
  void set_ewt_temperature(sensor::Sensor *ewt_temperature) { this->ewt_temperature = ewt_temperature; };
  void set_reheating_temperature(sensor::Sensor *reheating_temperature)
  {
    this->reheating_temperature = reheating_temperature;
  };
  void set_kitchen_hood_temperature(sensor::Sensor *kitchen_hood_temperature)
  {
    this->kitchen_hood_temperature = kitchen_hood_temperature;
  };
  void set_return_air_level(sensor::Sensor *return_air_level) { this->return_air_level = return_air_level; };
  void set_supply_air_level(sensor::Sensor *supply_air_level) { this->supply_air_level = supply_air_level; };
  void set_supply_fan_active(binary_sensor::BinarySensor *supply_fan_active)
  {
    this->supply_fan_active = supply_fan_active;
  };
  void set_filter_status(text_sensor::TextSensor *filter_status) { this->filter_status = filter_status; };
  void set_filter_status_full(binary_sensor::BinarySensor *filter_status_full)
  {
    this->filter_status_full = filter_status_full;
  };
  void set_bypass_factor(sensor::Sensor *bypass_factor) { this->bypass_factor = bypass_factor; };
  void set_bypass_step(sensor::Sensor *bypass_step) { this->bypass_step = bypass_step; };
  void set_bypass_correction(sensor::Sensor *bypass_correction) { this->bypass_correction = bypass_correction; };
  void set_bypass_open_hours(sensor::Sensor *bypass_open_hours) { this->bypass_open_hours = bypass_open_hours; };
  void set_motor_current_bypass(sensor::Sensor *motor_current_bypass)
  {
    this->motor_current_bypass = motor_current_bypass;
  };
  void set_motor_current_preheating(sensor::Sensor *motor_current_preheating)
  {
    this->motor_current_preheating = motor_current_preheating;
  };
  void set_preheating_hours(sensor::Sensor *preheating_hours) { this->preheating_hours = preheating_hours; };
  void set_preheating_valve(text_sensor::TextSensor *preheating_valve) { this->preheating_valve = preheating_valve; };
  void set_level0_hours(sensor::Sensor *level0_hours) { this->level0_hours = level0_hours; };
  void set_level1_hours(sensor::Sensor *level1_hours) { this->level1_hours = level1_hours; };
  void set_level2_hours(sensor::Sensor *level2_hours) { this->level2_hours = level2_hours; };
  void set_level3_hours(sensor::Sensor *level3_hours) { this->level3_hours = level3_hours; };
  void set_frost_protection_active(binary_sensor::BinarySensor *frost_protection_active)
  {
    this->frost_protection_active = frost_protection_active;
  };
  void set_frost_protection_hours(sensor::Sensor *frost_protection_hours)
  {
    this->frost_protection_hours = frost_protection_hours;
  };
  void set_frost_protection_minutes(sensor::Sensor *frost_protection_minutes)
  {
    this->frost_protection_minutes = frost_protection_minutes;
  };
  void set_frost_protection_level(text_sensor::TextSensor *frost_protection_level)
  {
    this->frost_protection_level = frost_protection_level;
  };
  void set_filter_hours(sensor::Sensor *filter_hours) { this->filter_hours = filter_hours; };
  void set_summer_mode(binary_sensor::BinarySensor *summer_mode) { this->summer_mode = summer_mode; };
  void set_p10_active(binary_sensor::BinarySensor *p10_active) { this->p10_active = p10_active; };
  void set_p11_active(binary_sensor::BinarySensor *p11_active) { this->p11_active = p11_active; };
  void set_p12_active(binary_sensor::BinarySensor *p12_active) { this->p12_active = p12_active; };
  void set_p13_active(binary_sensor::BinarySensor *p13_active) { this->p13_active = p13_active; };
  void set_p14_active(binary_sensor::BinarySensor *p14_active) { this->p14_active = p14_active; };
  void set_p15_active(binary_sensor::BinarySensor *p15_active) { this->p15_active = p15_active; };
  void set_p16_active(binary_sensor::BinarySensor *p16_active) { this->p16_active = p16_active; };
  void set_p17_active(binary_sensor::BinarySensor *p17_active) { this->p17_active = p17_active; };
  void set_p18_active(binary_sensor::BinarySensor *p18_active) { this->p18_active = p18_active; };
  void set_p19_active(binary_sensor::BinarySensor *p19_active) { this->p19_active = p19_active; };
  void set_p90_active(binary_sensor::BinarySensor *p90_active) { this->p90_active = p90_active; };
  void set_p91_active(binary_sensor::BinarySensor *p91_active) { this->p91_active = p91_active; };
  void set_p92_active(binary_sensor::BinarySensor *p92_active) { this->p92_active = p92_active; };
  void set_p93_active(binary_sensor::BinarySensor *p93_active) { this->p93_active = p93_active; };
  void set_p94_active(binary_sensor::BinarySensor *p94_active) { this->p94_active = p94_active; };
  void set_p95_active(binary_sensor::BinarySensor *p95_active) { this->p95_active = p95_active; };
  void set_p96_active(binary_sensor::BinarySensor *p96_active) { this->p96_active = p96_active; };
  void set_p97_active(binary_sensor::BinarySensor *p97_active) { this->p97_active = p97_active; };
  void set_bathroom_switch_on_delay_minutes(sensor::Sensor *bathroom_switch_on_delay_minutes)
  {
    this->bathroom_switch_on_delay_minutes = bathroom_switch_on_delay_minutes;
  };
  void set_bathroom_switch_off_delay_minutes(sensor::Sensor *bathroom_switch_off_delay_minutes)
  {
    this->bathroom_switch_off_delay_minutes = bathroom_switch_off_delay_minutes;
  };
  void set_l1_switch_off_delay_minutes(sensor::Sensor *l1_switch_off_delay_minutes)
  {
    this->l1_switch_off_delay_minutes = l1_switch_off_delay_minutes;
  };
  void set_boost_ventilation_minutes(sensor::Sensor *boost_ventilation_minutes)
  {
    this->boost_ventilation_minutes = boost_ventilation_minutes;
  };
  void set_filter_warning_weeks(sensor::Sensor *filter_warning_weeks)
  {
    this->filter_warning_weeks = filter_warning_weeks;
  };
  void set_rf_high_time_short_minutes(sensor::Sensor *rf_high_time_short_minutes)
  {
    this->rf_high_time_short_minutes = rf_high_time_short_minutes;
  };
  void set_rf_high_time_long_minutes(sensor::Sensor *rf_high_time_long_minutes)
  {
    this->rf_high_time_long_minutes = rf_high_time_long_minutes;
  };
  void set_extractor_hood_switch_off_delay_minutes(sensor::Sensor *extractor_hood_switch_off_delay_minutes)
  {
    this->extractor_hood_switch_off_delay_minutes = extractor_hood_switch_off_delay_minutes;
  };
  void set_return_air_level_absent(ComfoAirNumber *number)
  {
    this->return_air_level_absent = number;
    if (number != nullptr)
      number->set_parent(this);
  }
  void set_return_air_level_low(ComfoAirNumber *number)
  {
    this->return_air_level_low = number;
    if (number != nullptr)
      number->set_parent(this);
  }
  void set_return_air_level_medium(ComfoAirNumber *number)
  {
    this->return_air_level_medium = number;
    if (number != nullptr)
      number->set_parent(this);
  }
  void set_return_air_level_high(ComfoAirNumber *number)
  {
    this->return_air_level_high = number;
    if (number != nullptr)
      number->set_parent(this);
  }
  void set_supply_air_level_absent(ComfoAirNumber *number)
  {
    this->supply_air_level_absent = number;
    if (number != nullptr)
      number->set_parent(this);
  }
  void set_supply_air_level_low(ComfoAirNumber *number)
  {
    this->supply_air_level_low = number;
    if (number != nullptr)
      number->set_parent(this);
  }
  void set_supply_air_level_medium(ComfoAirNumber *number)
  {
    this->supply_air_level_medium = number;
    if (number != nullptr)
      number->set_parent(this);
  }
  void set_supply_air_level_high(ComfoAirNumber *number)
  {
    this->supply_air_level_high = number;
    if (number != nullptr)
      number->set_parent(this);
  }
  void set_sync_fan_levels(ComfoAirSyncButton *button)
  {
    this->sync_button_ = button;
    if (button != nullptr)
      button->set_parent(this);
  }
  void set_error_status(text_sensor::TextSensor *sensor) { this->error_status = sensor; }
  void set_filter_reset(ComfoAirFilterResetButton *button)
  {
    this->filter_reset_button_ = button;
    if (button != nullptr)
      button->set_parent(this);
  }
  void set_error_reset(ComfoAirErrorResetButton *button)
  {
    this->error_reset_button_ = button;
    if (button != nullptr)
      button->set_parent(this);
  }
};

inline const char *ComfoAirComponent::unit_size_text_label_(uint8_t raw_size) const
{
  switch (raw_size)
  {
  case 1:
    return "Large";
  case 2:
    return "Small";
  default:
    return "Unknown";
  }
}

inline const char *ComfoAirComponent::unit_size_option_label_(uint8_t raw_size) const
{
  switch (raw_size)
  {
  case 1:
    return "Large";
  case 2:
    return "Small";
  default:
    return nullptr;
  }
}

inline void ComfoAirComponent::publish_size_entities_(uint8_t raw_size)
{
  current_unit_size_ = raw_size;
  if (size != nullptr)
  {
    size->publish_state(unit_size_text_label_(raw_size));
  }
  if (size_select_ != nullptr)
  {
    if (const char *option = unit_size_option_label_(raw_size))
    {
      size_select_->publish_state(option);
    }
    else
    {
      ESP_LOGW(TAG, "Unsupported unit size value: %u", raw_size);
    }
  }
}

inline bool ComfoAirComponent::set_unit_size(uint8_t raw_size)
{
  if (raw_size != 1 && raw_size != 2)
  {
    ESP_LOGW(TAG, "Ignoring invalid unit size request: %u", raw_size);
    return false;
  }

  if (!status_payload_valid_)
  {
    ESP_LOGW(TAG, "Unit size cannot be changed before initial status is received");
    publish_size_entities_(current_unit_size_);
    return false;
  }

  uint8_t payload[sizeof(status_payload_)];
  memcpy(payload, status_payload_, sizeof(status_payload_));
  payload[3] = raw_size;

  ESP_LOGI(TAG, "Setting unit size to %s", unit_size_text_label_(raw_size));
  if (!send_control_command_(CMD_SET_STATUS, payload, sizeof(payload)))
  {
    publish_size_entities_(current_unit_size_);
    return false;
  }

  this->refresh_status_ = true;

  return true;
}

inline void ComfoAirComponent::set_size_select(ComfoAirSizeSelect *size_select)
{
  this->size_select_ = size_select;
  if (this->size_select_ != nullptr)
  {
    this->size_select_->set_parent(this);
    if (const char *option = this->unit_size_option_label_(this->current_unit_size_))
    {
      this->size_select_->publish_state(option);
    }
  }
}

inline void ComfoAirSizeSelect::control(size_t index)
{
  if (this->parent_ == nullptr)
  {
    ESP_LOGW(TAG, "Unit size select has no parent component configured");
    return;
  }

  // Option order from __init__.py: Large (raw 1), Small (raw 2).
  uint8_t raw_size = 0;
  switch (index)
  {
  case 0:
    raw_size = 1;
    break;
  case 1:
    raw_size = 2;
    break;
  default:
    ESP_LOGW(TAG, "Unit size select index %zu not supported", index);
    return;
  }

  if (!this->parent_->set_unit_size(raw_size))
  {
    if (const char *current_option = this->parent_->unit_size_option_label_(this->parent_->current_unit_size_))
    {
      this->publish_state(current_option);
    }
  }
}

inline void ComfoAirNumber::control(float value)
{
  if (this->parent_ != nullptr)
  {
    this->parent_->set_fan_percentage_(this, value);
  }
}

inline void ComfoAirSyncButton::press_action()
{
  if (this->parent_ != nullptr)
  {
    this->parent_->set_fan_percentages();
  }
}

inline void ComfoAirFilterResetButton::press_action()
{
  if (this->parent_ != nullptr)
    this->parent_->filter_reset();
}

inline void ComfoAirErrorResetButton::press_action()
{
  if (this->parent_ != nullptr)
    this->parent_->error_reset();
}

inline void ComfoAirSettingNumber::control(float value)
{
  if (this->parent_ != nullptr)
    this->parent_->set_setting_number_(this, value);
}

inline void ComfoAirOptionSwitch::write_state(bool state)
{
  if (this->parent_ != nullptr)
    this->parent_->set_option_(this->option_, state);
}

inline void ComfoAirSettingSelect::control(size_t index)
{
  if (this->parent_ != nullptr)
    this->parent_->set_setting_select_(this->setting_, index);
}

inline void ComfoAirActionButton::press_action()
{
  if (this->parent_ != nullptr)
    this->parent_->run_action_(this->action_);
}

} // namespace comfoair
} // namespace esphome

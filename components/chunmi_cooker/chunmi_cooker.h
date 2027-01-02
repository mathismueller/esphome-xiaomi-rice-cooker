#pragma once

#include <queue>
#include <string>

#include "esphome/core/component.h"
#include "esphome/components/uart/uart.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/button/button.h"
#include "esphome/components/select/select.h"
#include "esphome/core/automation.h"

#ifdef USE_ESP8266
#include <pgmspace.h>
#define CHUNMI_PROGMEM PROGMEM
#else
#define CHUNMI_PROGMEM
#endif

namespace esphome {
namespace chunmi_cooker {

namespace profiles {
// Stock 242-hex character cooking profiles for IHFB01CM (chunmi.cooker.normal2).
// Stored in flash (PROGMEM) on ESP8266 to save ~2.2 KB of DRAM.
static const char JINGZHU[] CHUNMI_PROGMEM =
    "0001E101000000000000800200A00069030103730000085A020000EB006B040103740000095A0400012D006E0501037400000A5A0401FFFF00700601047600000C5A0401052D0A0F3C0A1E91FF820E01FF05FF78826EFF10FF786E02690F0DFF826EFF691000FF826EFF69100069FF5AFF00000000000081E9";

static const char KUAIZHU[] CHUNMI_PROGMEM =
    "0002E100280000000000800200D20069030103730000075A0200012D006B040103740000075A02000182006E050003740000095A0401FFFF0070060004760000095A040100280A063C0D1E91FF820E01FF05FF78826EFF10FF786E02690F0FFF826EFF69100082826EFF69100069FF5AFF00000000000015B6";

static const char ZHUZHOU[] CHUNMI_PROGMEM =
    "0003E2011E04000028008000019055140601001600000000000001B855140601001900000000000001E0561406000020000000000000FFFF57140600002200000000000000280A0082001E914E730E01001E82FF736E0610FF756E02690A1E75826E0269100F75826E0269100069005A000000000000001A2B";

static const char BAOWEN[] CHUNMI_PROGMEM =
    "00040C180018000001000045000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000280A0082001E914E730801001E82FF736E0610FF756E02690A0F75826E0169101E75826E0169100069005A000000000000001BA2";

static const char CAKE[] CHUNMI_PROGMEM =
    "010088010001000028000012000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000280A003C00089178320600001E8278666E041000826E00690FFF96666E0469100082826E0069100069005A00000000000000B267";

static const char YOGHURT[] CHUNMI_PROGMEM =
    "01010908000C000600000040000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000280A0F270300915573000000008278736E001000756E0028050075826E002810FF75276E0228100069005A00000000000000B9BF";

static const char COOKING[] CHUNMI_PROGMEM =
    "010366001E0100000A010540000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000280A003C001E9155730E0000008278736E001000756E00690A0075826E006910FF756E6E0869100069005A00000000000000F462";

static const char SUSHI_RICE[] CHUNMI_PROGMEM =
    "0105E100320000000002800200780069030103730000085A020000B4006B040103740000095A04000140006E0501037400000A5A0401FFFF00700601047600000C5A040103840A0F3C0A1E91FF820E01FF05FF78826EFF10FF786E02690F0DFF826EFF691000FF826EFF69100069FF5AFF000000000000FB8B";

static const char EXPRESS_RICE[] CHUNMI_PROGMEM =
    "0106E1001E00000000018002005A0069030103730000075A02000078006B040103740000075A0200012C006E050103740000095A0401FFFF0070060104760000095A040101680A0F3C0A1E91FF820E01FF05FF78826EFF10FF786E02690F0DFF826EFF691000FF826EFF69100069FF5AFF00000000000021A8";

static const char HOTPOT[] CHUNMI_PROGMEM =
    "01070B02000400001E000040000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000280A00640400915573000000008278736E001000756E005F000075826E005F10FF75646E045F100069005A000000000000006625";

static const char SOUS_VIDE[] CHUNMI_PROGMEM =
    "01080B02001800001E000040000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000280A003C0300915573000000008278736E001000756E003C050075826E003C10FF753C6E033C100069005A000000000000007F10";

static const char CHOCOLATE_MELT[] CHUNMI_PROGMEM =
    "01090B002D0400000A000040000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000280A002D0200915573000000008278736E001000756E002D020075826E002D10FF752D6E022D100069005A000000000000000505";

static const char CHOCOLATE_TEMPER[] CHUNMI_PROGMEM =
    "010A0B02000800000F000040000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000280A001F0100915573000000008278736E001000756E001F000075826E001F10FF751F6E011F200069005A000000000000004EFB";
}  // namespace profiles

class ChunmiCooker : public PollingComponent, public uart::UARTDevice {
 public:
  void setup() override;
  void loop() override;
  void update() override;
  void dump_config() override;

  // Sensor Setters
  void set_temperature_sensor(sensor::Sensor *s) { this->temperature_sensor_ = s; }
  void set_lid_temperature_sensor(sensor::Sensor *s) { this->lid_temperature_sensor_ = s; }
  void set_remaining_time_sensor(sensor::Sensor *s) { this->remaining_time_sensor_ = s; }
  void set_duration_sensor(sensor::Sensor *s) { this->duration_sensor_ = s; }
  void set_delay_time_sensor(sensor::Sensor *s) { this->delay_time_sensor_ = s; }

  // Text Sensor Setters
  void set_mode_text_sensor(text_sensor::TextSensor *s) { this->mode_text_sensor_ = s; }
  void set_stage_text_sensor(text_sensor::TextSensor *s) { this->stage_text_sensor_ = s; }
  void set_menu_text_sensor(text_sensor::TextSensor *s) { this->menu_text_sensor_ = s; }
  void set_last_button_text_sensor(text_sensor::TextSensor *s) { this->last_button_text_sensor_ = s; }
  void set_last_event_text_sensor(text_sensor::TextSensor *s) { this->last_event_text_sensor_ = s; }
  void set_raw_status_text_sensor(text_sensor::TextSensor *s) { this->raw_status_text_sensor_ = s; }
  void set_hardware_version_text_sensor(text_sensor::TextSensor *s) { this->hardware_version_text_sensor_ = s; }
  void set_mcu_version_text_sensor(text_sensor::TextSensor *s) { this->mcu_version_text_sensor_ = s; }
  void set_error_text_sensor(text_sensor::TextSensor *s) { this->error_text_sensor_ = s; }
  void set_favorite_text_sensor(text_sensor::TextSensor *s) { this->favorite_text_sensor_ = s; }

  // Binary Sensor Setters
  void set_pot_present_binary_sensor(binary_sensor::BinarySensor *s) { this->pot_present_binary_sensor_ = s; }
  void set_error_binary_sensor(binary_sensor::BinarySensor *s) { this->error_binary_sensor_ = s; }
  void set_auto_keep_warm_binary_sensor(binary_sensor::BinarySensor *s) { this->auto_keep_warm_binary_sensor_ = s; }

  // Select Setter
  void set_menu_select(select::Select *s) { this->menu_select_ = s; }

  // Command Execution & Dispatch
  void cancel();
  void acknowledge();
  void mute();
  void refresh();
  void start_profile(const std::string &profile);
  void set_menu_profile(const std::string &profile);
  void select_menu_by_name(const std::string &name);
  void start_selected_menu();
  void start_with_duration(const std::string &menu, uint16_t minutes);
  void start_temp_hold(uint8_t target_temp, uint16_t minutes);
  void start_hotpot();
  void set_hotpot_temp(uint8_t temp, bool apply_if_running = false);
  void set_hotpot_power(const std::string &level, bool apply_if_running = false);
  void set_selected_as_favorite();
  void set_interaction(const std::string &settings, uint8_t led_sec, uint8_t lid_sec, uint8_t alarm_sec);
  void set_led_timeout(uint8_t sec);
  void set_lid_warning_timeout(uint8_t sec);
  void set_alarm_delay(uint8_t sec);
  void start_favorite();
  void send_raw_command(const std::string &cmd);
  void request_temp_history();
  void set_network_state(const std::string &state);
  void queue_command(const std::string &cmd);

 protected:
  void handle_line_(const std::string &line);
  void parse_json_result_(const std::string &json_str);
  void handle_event_(const std::string &event_str);
  void handle_props_(const std::string &props_str);
  std::string build_hotpot_profile_(uint8_t target_temp, uint16_t minutes = 0) const;
  void schedule_hotpot_apply_();
  void clear_hotpot_pending_();

  std::string rx_buffer_;
  std::queue<std::string> command_queue_;
  bool handshake_done_{false};
  bool is_running_{false};
  bool has_fault_event_{false};
  std::string last_mode_;
  std::string last_stage_;
  float last_remaining_{-1.0f};
  uint8_t hotpot_temp_{100};
  uint8_t hotpot_ih_duty_{4};
  uint8_t hotpot_ih_period_{16};
  bool hotpot_apply_pending_{false};
  uint32_t hotpot_apply_due_ms_{0};
  bool hotpot_restart_waiting_{false};
  uint32_t hotpot_restart_sent_ms_{0};
  uint16_t hotpot_restart_remaining_{120};

  // Interaction & Settings tracking
  std::string current_settings_{"060f"};
  uint8_t current_interaction_flags_{0x01};
  uint8_t current_led_sec_{5};
  uint8_t current_lid_sec_{4};
  uint8_t current_alarm_sec_{21};
  std::string favorite_raw_{""};

  // Sensors
  sensor::Sensor *temperature_sensor_{nullptr};
  sensor::Sensor *lid_temperature_sensor_{nullptr};
  sensor::Sensor *remaining_time_sensor_{nullptr};
  sensor::Sensor *duration_sensor_{nullptr};
  sensor::Sensor *delay_time_sensor_{nullptr};

  // Text Sensors
  text_sensor::TextSensor *mode_text_sensor_{nullptr};
  text_sensor::TextSensor *stage_text_sensor_{nullptr};
  text_sensor::TextSensor *menu_text_sensor_{nullptr};
  text_sensor::TextSensor *last_button_text_sensor_{nullptr};
  text_sensor::TextSensor *last_event_text_sensor_{nullptr};
  text_sensor::TextSensor *error_text_sensor_{nullptr};
  text_sensor::TextSensor *favorite_text_sensor_{nullptr};
  text_sensor::TextSensor *raw_status_text_sensor_{nullptr};
  text_sensor::TextSensor *hardware_version_text_sensor_{nullptr};
  text_sensor::TextSensor *mcu_version_text_sensor_{nullptr};

  // Binary Sensors
  binary_sensor::BinarySensor *pot_present_binary_sensor_{nullptr};
  binary_sensor::BinarySensor *error_binary_sensor_{nullptr};
  binary_sensor::BinarySensor *auto_keep_warm_binary_sensor_{nullptr};

  // Select
  select::Select *menu_select_{nullptr};
};

// Select Component
class MenuSelect : public select::Select, public Parented<ChunmiCooker> {
 protected:
  void control(const std::string &value) override {
    if (this->parent_ != nullptr) {
      this->parent_->select_menu_by_name(value);
    }
  }
};

// Button Component
enum class CookerButtonAction : uint8_t {
  CANCEL,
  ACKNOWLEDGE,
  MUTE,
  REFRESH,
  START_SELECTED_MENU,
  START_FAVORITE,
  SET_SELECTED_AS_FAVORITE,
  START_STANDARD_RICE,
  START_QUICK_RICE,
  START_PORRIDGE,
  START_KEEP_WARM,
  START_COOKING,
  START_CAKE,
  START_YOGHURT,
  START_SUSHI_RICE,
  START_EXPRESS_RICE,
  START_HOTPOT,
  START_SOUS_VIDE,
  START_CHOCOLATE_MELT,
  START_CHOCOLATE_TEMPER,
};

class CookerButton : public button::Button, public Parented<ChunmiCooker> {
 public:
  explicit CookerButton(CookerButtonAction action) : action_(action) {}

 protected:
  void press_action() override;
  CookerButtonAction action_;
};

// Automations & Actions
template<typename... Ts> class StartAction : public Action<Ts...> {
 public:
  StartAction(ChunmiCooker *parent) : parent_(parent) {}
  TEMPLATABLE_VALUE(std::string, profile)
  void play(Ts... x) override {
    this->parent_->start_profile(this->profile_.value(x...));
  }
 protected:
  ChunmiCooker *parent_;
};

template<typename... Ts> class SetMenuAction : public Action<Ts...> {
 public:
  SetMenuAction(ChunmiCooker *parent) : parent_(parent) {}
  TEMPLATABLE_VALUE(std::string, profile)
  void play(Ts... x) override {
    this->parent_->set_menu_profile(this->profile_.value(x...));
  }
 protected:
  ChunmiCooker *parent_;
};

template<typename... Ts> class CancelAction : public Action<Ts...> {
 public:
  CancelAction(ChunmiCooker *parent) : parent_(parent) {}
  void play(Ts... x) override {
    this->parent_->cancel();
  }
 protected:
  ChunmiCooker *parent_;
};

template<typename... Ts> class SendRawAction : public Action<Ts...> {
 public:
  SendRawAction(ChunmiCooker *parent) : parent_(parent) {}
  TEMPLATABLE_VALUE(std::string, command)
  void play(Ts... x) override {
    this->parent_->send_raw_command(this->command_.value(x...));
  }
 protected:
  ChunmiCooker *parent_;
};

template<typename... Ts> class SetInteractionAction : public Action<Ts...> {
 public:
  SetInteractionAction(ChunmiCooker *parent) : parent_(parent) {}
  TEMPLATABLE_VALUE(std::string, settings)
  TEMPLATABLE_VALUE(uint8_t, led_sec)
  TEMPLATABLE_VALUE(uint8_t, lid_sec)
  TEMPLATABLE_VALUE(uint8_t, alarm_sec)
  void play(Ts... x) override {
    this->parent_->set_interaction(
      this->settings_.value(x...),
      this->led_sec_.value(x...),
      this->lid_sec_.value(x...),
      this->alarm_sec_.value(x...)
    );
  }
 protected:
  ChunmiCooker *parent_;
};

}  // namespace chunmi_cooker
}  // namespace esphome

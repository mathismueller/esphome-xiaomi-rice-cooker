#include <cctype>
#include <cstdlib>
#include <cstring>

#include "chunmi_cooker.h"
#include "esphome/core/log.h"
#include "esphome/core/helpers.h"
#include "esphome/core/defines.h"
#include "esphome/core/application.h"

#include "esphome/components/json/json_util.h"

namespace esphome {
namespace chunmi_cooker {

static const char *const TAG = "chunmi_cooker";

namespace {

struct MenuEntry {
  const char *id;
  const char *name;
  const char *alt_name;
  const char *profile;
};

constexpr MenuEntry MENU_ENTRIES[] = {
    {"0001", "Standard Rice", nullptr, profiles::JINGZHU},
    {"0002", "Quick Rice", nullptr, profiles::KUAIZHU},
    {"0003", "Porridge", nullptr, profiles::ZHUZHOU},
    {"0004", "Keep Warm", nullptr, profiles::BAOWEN},
    {"0100", "Cake", nullptr, profiles::CAKE},
    {"0101", "Yoghurt", nullptr, profiles::YOGHURT},
    {"0102", "Reheat Rice", nullptr, nullptr},
    {"0103", "Cooking / Steam", nullptr, profiles::COOKING},
    {"0104", "Sweet Rice", nullptr, nullptr},
    {"0105", "Sushi Rice (Experimental)", "Sushi Rice", profiles::SUSHI_RICE},
    {"0106", "Express Rice (Experimental)", "Express Rice", profiles::EXPRESS_RICE},
    {"0107", "Hotpot", nullptr, profiles::HOTPOT},
    {"0108", "Sous-Vide", nullptr, profiles::SOUS_VIDE},
    {"0109", "Chocolate Melt", nullptr, profiles::CHOCOLATE_MELT},
    {"010A", "Chocolate Temper", nullptr, profiles::CHOCOLATE_TEMPER},
    {"010B", "Temp Hold", nullptr, nullptr},
};

const MenuEntry *find_menu_by_id(const std::string &id) {
  for (const auto &entry : MENU_ENTRIES) {
    if (id.length() != strlen(entry.id)) {
      continue;
    }
    bool match = true;
    for (size_t i = 0; i < id.length(); i++) {
      if (std::tolower(static_cast<unsigned char>(id[i])) !=
          std::tolower(static_cast<unsigned char>(entry.id[i]))) {
        match = false;
        break;
      }
    }
    if (match) {
      return &entry;
    }
  }
  return nullptr;
}

const MenuEntry *find_menu_by_name(const std::string &name) {
  for (const auto &entry : MENU_ENTRIES) {
    if (name == entry.name || (entry.alt_name != nullptr && name == entry.alt_name)) {
      return &entry;
    }
  }
  return nullptr;
}

static uint16_t crc16_ccitt_zero(const uint8_t *data, size_t len) {
  uint16_t crc = 0x0000;
  for (size_t i = 0; i < len; i++) {
    crc ^= static_cast<uint16_t>(data[i]) << 8;
    for (int bit = 0; bit < 8; bit++) {
      if (crc & 0x8000) {
        crc = static_cast<uint16_t>((crc << 1) ^ 0x1021);
      } else {
        crc = static_cast<uint16_t>(crc << 1);
      }
    }
  }
  return crc;
}

static int hex_nibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static bool decode_profile_hex(const std::string &profile, uint8_t raw[121]) {
  if (profile.length() != 242) {
    return false;
  }
  for (size_t i = 0; i < 121; i++) {
    int hi = hex_nibble(profile[i * 2]);
    int lo = hex_nibble(profile[i * 2 + 1]);
    if (hi < 0 || lo < 0) {
      return false;
    }
    raw[i] = static_cast<uint8_t>((hi << 4) | lo);
  }
  return true;
}

static void encode_profile_hex(uint8_t raw[121], std::string &profile) {
  uint16_t crc = crc16_ccitt_zero(raw, 119);
  raw[119] = static_cast<uint8_t>((crc >> 8) & 0xFF);
  raw[120] = static_cast<uint8_t>(crc & 0xFF);
  profile.resize(242);
  static const char HEX_CHARS[] = "0123456789ABCDEF";
  for (size_t i = 0; i < 121; i++) {
    profile[i * 2] = HEX_CHARS[(raw[i] >> 4) & 0x0F];
    profile[i * 2 + 1] = HEX_CHARS[raw[i] & 0x0F];
  }
}

static bool patch_profile_duration(std::string &profile, uint16_t minutes, uint16_t &applied_minutes) {
  // Expected 242 hex chars (121 bytes): bytes 3..4 = HH:MM nominal, 5..6 = max, 7..8 = min, 119..120 = CRC-16 BE.
  uint8_t raw[121];
  if (!decode_profile_hex(profile, raw)) {
    return false;
  }

  uint16_t min_dur = static_cast<uint16_t>(raw[7]) * 60 + raw[8];
  uint16_t max_dur = static_cast<uint16_t>(raw[5]) * 60 + raw[6];
  if (max_dur == 0) {
    // Fixed-duration profile: cannot safely override duration.
    applied_minutes = static_cast<uint16_t>(raw[3]) * 60 + raw[4];
    return false;
  }
  uint16_t clamped = minutes;
  if (clamped < min_dur) clamped = min_dur;
  if (clamped > max_dur) clamped = max_dur;
  if (clamped > 23 * 60 + 59) clamped = 23 * 60 + 59;

  raw[3] = static_cast<uint8_t>(clamped / 60);
  raw[4] = static_cast<uint8_t>(clamped % 60);
  encode_profile_hex(raw, profile);
  applied_minutes = clamped;
  return true;
}

static std::string load_profile(const char *profile_p) {
#ifdef USE_ESP8266
  size_t len = strlen_P(profile_p);
  std::string out(len, '\0');
  memcpy_P(out.data(), profile_p, len);
  return out;
#else
  return std::string(profile_p);
#endif
}

static bool is_hex_pair(const char *p) {
  return std::isxdigit(static_cast<unsigned char>(p[0])) &&
         std::isxdigit(static_cast<unsigned char>(p[1]));
}

static int parse_hex_byte(const char *p) {
  char hex[3] = {p[0], p[1], '\0'};
  return static_cast<int>(strtol(hex, nullptr, 16));
}

static bool is_decimal_code(const std::string &s) {
  if (s.empty() || s.length() > 3) {
    return false;
  }
  for (char c : s) {
    if (!std::isdigit(static_cast<unsigned char>(c))) {
      return false;
    }
  }
  return true;
}

}  // namespace

void CookerButton::press_action() {
  if (this->parent_ == nullptr) {
    return;
  }
  switch (this->action_) {
    case CookerButtonAction::CANCEL: this->parent_->cancel(); break;
    case CookerButtonAction::ACKNOWLEDGE: this->parent_->acknowledge(); break;
    case CookerButtonAction::MUTE: this->parent_->mute(); break;
    case CookerButtonAction::REFRESH: this->parent_->refresh(); break;
    case CookerButtonAction::START_SELECTED_MENU: this->parent_->start_selected_menu(); break;
    case CookerButtonAction::START_FAVORITE: this->parent_->start_favorite(); break;
    case CookerButtonAction::SET_SELECTED_AS_FAVORITE: this->parent_->set_selected_as_favorite(); break;
    case CookerButtonAction::START_STANDARD_RICE: this->parent_->start_profile(load_profile(profiles::JINGZHU)); break;
    case CookerButtonAction::START_QUICK_RICE: this->parent_->start_profile(load_profile(profiles::KUAIZHU)); break;
    case CookerButtonAction::START_PORRIDGE: this->parent_->start_profile(load_profile(profiles::ZHUZHOU)); break;
    case CookerButtonAction::START_KEEP_WARM: this->parent_->start_profile(load_profile(profiles::BAOWEN)); break;
    case CookerButtonAction::START_COOKING: this->parent_->start_profile(load_profile(profiles::COOKING)); break;
    case CookerButtonAction::START_CAKE: this->parent_->start_profile(load_profile(profiles::CAKE)); break;
    case CookerButtonAction::START_YOGHURT: this->parent_->start_profile(load_profile(profiles::YOGHURT)); break;
    case CookerButtonAction::START_SUSHI_RICE: this->parent_->start_profile(load_profile(profiles::SUSHI_RICE)); break;
    case CookerButtonAction::START_EXPRESS_RICE: this->parent_->start_profile(load_profile(profiles::EXPRESS_RICE)); break;
    case CookerButtonAction::START_HOTPOT: this->parent_->start_hotpot(); break;
    case CookerButtonAction::START_SOUS_VIDE: this->parent_->start_profile(load_profile(profiles::SOUS_VIDE)); break;
    case CookerButtonAction::START_CHOCOLATE_MELT: this->parent_->start_profile(load_profile(profiles::CHOCOLATE_MELT)); break;
    case CookerButtonAction::START_CHOCOLATE_TEMPER: this->parent_->start_profile(load_profile(profiles::CHOCOLATE_TEMPER)); break;
  }
}

void ChunmiCooker::queue_command(const std::string &cmd) {
  if (this->command_queue_.size() >= 10) {
    ESP_LOGW(TAG, "Command queue full (10 items), discarding oldest command");
    this->command_queue_.pop();
  }
  this->command_queue_.push(cmd);
}

void ChunmiCooker::set_network_state(const std::string &state) {
  ESP_LOGI(TAG, "Queueing network state change: %s", state.c_str());
  this->queue_command("down MIIO_net_change " + state + "\r");
}

void ChunmiCooker::cancel() {
  this->clear_hotpot_pending_();
  ESP_LOGI(TAG, "Executing Cancel / Stop: down set_func \"end02\"");
  if (this->last_button_text_sensor_ != nullptr) {
    this->last_button_text_sensor_->publish_state("Cancel");
  }
  this->queue_command("down set_func \"end02\"\r");
  this->queue_command("down get_prop \"all\"\r");
}

void ChunmiCooker::acknowledge() {
  ESP_LOGW(TAG, "Acknowledge skipped: down set_func \"ack\" does not exist in LPC11xx MCU firmware");
  if (this->last_button_text_sensor_ != nullptr) {
    this->last_button_text_sensor_->publish_state("Acknowledge (Unsupported)");
  }
}

void ChunmiCooker::mute() {
  ESP_LOGI(TAG, "Executing Mute / Disable Warnings: down set_func \"nowarn\"");
  if (this->last_button_text_sensor_ != nullptr) {
    this->last_button_text_sensor_->publish_state("Mute");
  }
  this->queue_command("down set_func \"nowarn\"\r");
}

void ChunmiCooker::refresh() {
  ESP_LOGI(TAG, "Manual Status Refresh: down get_prop \"all\"");
  if (this->last_button_text_sensor_ != nullptr) {
    this->last_button_text_sensor_->publish_state("Refresh");
  }
  this->queue_command("down get_prop \"all\"\r");
}

void ChunmiCooker::start_profile(const std::string &profile) {
  this->clear_hotpot_pending_();
  ESP_LOGI(TAG, "Starting cooking profile: %.16s...", profile.c_str());
  if (this->last_button_text_sensor_ != nullptr) {
    this->last_button_text_sensor_->publish_state("Start");
  }
  this->queue_command("down set_start \"" + profile + "\"\r");
  this->queue_command("down get_prop \"all\"\r");
}

void ChunmiCooker::set_menu_profile(const std::string &profile) {
  ESP_LOGI(TAG, "Selecting menu profile: %.16s...", profile.c_str());
  this->queue_command("down set_menu \"" + profile + "\"\r");
  this->queue_command("down get_prop \"all\"\r");
}

void ChunmiCooker::select_menu_by_name(const std::string &name) {
  ESP_LOGI(TAG, "Selecting menu by name: %s", name.c_str());
  const MenuEntry *entry = find_menu_by_name(name);
  if (entry != nullptr && entry->profile != nullptr) {
    this->set_menu_profile(load_profile(entry->profile));
  } else {
    ESP_LOGW(TAG, "Unknown or unsupported menu name: %s", name.c_str());
  }
}

void ChunmiCooker::start_selected_menu() {
  std::string current_menu = "Quick Rice";
  if (this->menu_text_sensor_ != nullptr && !this->menu_text_sensor_->state.empty()) {
    current_menu = this->menu_text_sensor_->state;
  }
  ESP_LOGI(TAG, "Starting currently selected menu: %s", current_menu.c_str());
  const MenuEntry *entry = find_menu_by_name(current_menu);
  if (entry != nullptr && strcmp(entry->id, "0107") == 0) {
    this->start_hotpot();
  } else if (entry != nullptr && entry->profile != nullptr) {
    this->start_profile(load_profile(entry->profile));
  } else {
    this->start_profile(load_profile(profiles::KUAIZHU));
  }
}

std::string ChunmiCooker::build_hotpot_profile_(uint8_t target_temp, uint16_t minutes) const {
  uint8_t temp = target_temp < 60 ? 60 : (target_temp > 115 ? 115 : target_temp);
  uint8_t lid_temp = temp < 95 ? temp : 95;
  std::string profile = load_profile(profiles::HOTPOT);
  uint8_t raw[121];
  if (!decode_profile_hex(profile, raw)) {
    ESP_LOGE(TAG, "Failed to decode HOTPOT template profile");
    return profile;
  }
  if (minutes > 0) {
    uint16_t dur = minutes > 240 ? 240 : minutes;
    raw[3] = static_cast<uint8_t>(dur / 60);
    raw[4] = static_cast<uint8_t>(dur % 60);
  }
  raw[0x48] = temp;
  raw[0x49] = this->hotpot_ih_duty_;
  raw[0x5C] = lid_temp;
  raw[0x63] = lid_temp;
  raw[0x67] = temp;
  raw[0x69] = this->hotpot_ih_duty_;
  raw[0x6A] = lid_temp;
  raw[0x6B] = this->hotpot_ih_period_;
  encode_profile_hex(raw, profile);
  return profile;
}

void ChunmiCooker::clear_hotpot_pending_() {
  this->hotpot_apply_pending_ = false;
  this->hotpot_restart_waiting_ = false;
}

void ChunmiCooker::schedule_hotpot_apply_() {
  if (!this->is_running_ || this->menu_text_sensor_ == nullptr ||
      this->menu_text_sensor_->state != "Hotpot") {
    return;
  }
  if (this->hotpot_restart_waiting_) {
    // Already waiting for MCU to stop; the pending restart will read the latest settings.
    ESP_LOGD(TAG, "Hotpot restart already waiting; latest settings will be applied");
    return;
  }
  this->hotpot_apply_pending_ = true;
  this->hotpot_apply_due_ms_ = millis() + 2000;
  ESP_LOGD(TAG, "Scheduled Hotpot restart in 2000 ms (target=%u C, IH=%u/%us)",
           this->hotpot_temp_, this->hotpot_ih_duty_, this->hotpot_ih_period_);
}

void ChunmiCooker::start_hotpot() {
  ESP_LOGI(TAG, "Starting Hotpot (0107) at target=%u C (IH %u/%us, lid 0/32s)",
           this->hotpot_temp_, this->hotpot_ih_duty_, this->hotpot_ih_period_);
  this->start_profile(this->build_hotpot_profile_(this->hotpot_temp_));
}

void ChunmiCooker::set_hotpot_temp(uint8_t temp, bool apply_if_running) {
  uint8_t clamped = temp < 60 ? 60 : (temp > 115 ? 115 : temp);
  this->hotpot_temp_ = clamped;
  ESP_LOGI(TAG, "Hotpot target temperature set to %u C", clamped);
  if (apply_if_running) {
    this->schedule_hotpot_apply_();
  }
}

void ChunmiCooker::set_hotpot_power(const std::string &level, bool apply_if_running) {
  uint8_t duty = 0;
  uint8_t period = 16;
  if (level == "Gentle") {
    duty = 3;
  } else if (level == "Medium") {
    duty = 4;
  } else if (level == "High") {
    duty = 6;
  } else {
    ESP_LOGW(TAG, "Unknown Hotpot power level '%s' (expected Gentle/Medium/High)", level.c_str());
    return;
  }
  this->hotpot_ih_duty_ = duty;
  this->hotpot_ih_period_ = period;
  ESP_LOGI(TAG, "Hotpot power set to %s (IH %u/%us)", level.c_str(), duty, period);
  if (apply_if_running) {
    this->schedule_hotpot_apply_();
  }
}

void ChunmiCooker::start_with_duration(const std::string &menu, uint16_t minutes) {
  const MenuEntry *entry = find_menu_by_name(menu);
  if (entry == nullptr) {
    entry = find_menu_by_id(menu);
  }
  if (entry == nullptr || entry->profile == nullptr) {
    ESP_LOGW(TAG, "Cannot start_with_duration: unknown or unsupported menu '%s'", menu.c_str());
    return;
  }
  std::string profile = (strcmp(entry->id, "0107") == 0)
                            ? this->build_hotpot_profile_(this->hotpot_temp_)
                            : load_profile(entry->profile);
  uint16_t applied_minutes = 0;
  if (!patch_profile_duration(profile, minutes, applied_minutes)) {
    ESP_LOGW(TAG, "Menu '%s' (%s) has fixed duration (%u min); starting with default duration",
             entry->name, entry->id, applied_minutes);
  } else if (applied_minutes != minutes) {
    ESP_LOGW(TAG, "Requested %u min for '%s' clamped to allowed range: %u min",
             minutes, entry->name, applied_minutes);
  } else {
    ESP_LOGI(TAG, "Starting '%s' (%s) with custom duration: %u min",
             entry->name, entry->id, applied_minutes);
  }
  this->start_profile(profile);
}

void ChunmiCooker::start_temp_hold(uint8_t target_temp, uint16_t minutes) {
  uint8_t temp = target_temp < 20 ? 20 : (target_temp > 115 ? 115 : target_temp);
  uint16_t dur = minutes < 1 ? 1 : (minutes > 23 * 60 + 59 ? 23 * 60 + 59 : minutes);

  uint8_t ih_duty = 3;
  uint8_t ih_period = 16;
  uint8_t lid_duty = 5;
  if (temp <= 36) {
    ih_duty = 1;
    ih_period = 32;
    lid_duty = 0;
  } else if (temp <= 49) {
    ih_duty = 2;
    ih_period = 16;
    lid_duty = 2;
  } else if (temp >= 75) {
    ih_duty = 4;
    ih_period = 16;
    lid_duty = 5;
  }

  std::string profile = load_profile(profiles::SOUS_VIDE);
  uint8_t raw[121];
  if (!decode_profile_hex(profile, raw)) {
    ESP_LOGE(TAG, "Failed to decode SOUS_VIDE template profile");
    return;
  }

  // Menu ID 0x010B ("Temp Hold"), adjustable 00:01..23:59, keep-warm off
  raw[0] = 0x01;
  raw[1] = 0x0B;
  raw[2] = 0x0B;
  raw[3] = static_cast<uint8_t>(dur / 60);
  raw[4] = static_cast<uint8_t>(dur % 60);
  raw[5] = 23;
  raw[6] = 59;
  raw[7] = 0;
  raw[8] = 1;

  // Patch Row 2 (skipped, dur=0), Row 6/7/8 lid cutoffs, and Row 8 hold parameters
  raw[0x47] = 0;
  raw[0x48] = temp;
  raw[0x49] = ih_duty;
  raw[0x5C] = temp;
  raw[0x5D] = lid_duty;
  raw[0x63] = temp;
  raw[0x65] = 0xFF;
  raw[0x66] = 117;
  raw[0x67] = temp;
  raw[0x69] = ih_duty;
  raw[0x6A] = temp;
  raw[0x6B] = ih_period;

  encode_profile_hex(raw, profile);
  ESP_LOGI(TAG, "Starting Temp Hold (010B): target=%u C, duration=%u min (IH %u/%us, lid %u/32s)",
           temp, dur, ih_duty, ih_period, lid_duty);
  this->start_profile(profile);
}

void ChunmiCooker::set_selected_as_favorite() {
  std::string current_menu;
  if (this->menu_select_ != nullptr && this->menu_select_->has_state()) {
    current_menu = this->menu_select_->current_option();
  } else if (this->menu_text_sensor_ != nullptr && !this->menu_text_sensor_->state.empty()) {
    current_menu = this->menu_text_sensor_->state;
  }
  const MenuEntry *entry = find_menu_by_name(current_menu);
  if (entry == nullptr || entry->profile == nullptr) {
    ESP_LOGW(TAG, "Cannot set favorite: unknown or unsupported menu '%s'", current_menu.c_str());
    return;
  }
  // MCU disassembly (0x6eae..0x6eb4): only profile IDs >= 0x0100 are persisted into slot 5 (0x100001c2 / flash 0xf3000).
  int menu_id = (strlen(entry->id) == 4 && is_hex_pair(entry->id) && is_hex_pair(entry->id + 2))
                    ? ((parse_hex_byte(entry->id) << 8) | parse_hex_byte(entry->id + 2))
                    : 0;
  if (menu_id < 0x0100) {
    ESP_LOGW(TAG, "Cannot set '%s' (%s) as favorite: MCU slot 5 only accepts extended profiles >= 0x0100",
             entry->name, entry->id);
    return;
  }
  ESP_LOGI(TAG, "Saving '%s' (%s) to MCU favorite slot 5 via set_menu", entry->name, entry->id);
  std::string profile = (strcmp(entry->id, "0107") == 0)
                            ? this->build_hotpot_profile_(this->hotpot_temp_)
                            : load_profile(entry->profile);
  this->set_menu_profile(profile);
}

void ChunmiCooker::set_interaction(const std::string &settings, uint8_t led_sec, uint8_t lid_sec, uint8_t alarm_sec) {
  // MCU parser (0x526a, 0x54e8..0x5588) expects comma-separated hex inside one quoted string:
  //   down set_interaction "<flags>,<led_hex>,<lid_hex>,<alarm_hex>"\r
  // flags bits: 0x01 = LED timeout enable, 0x02 = lid open warning enable, 0x04 = alarm/beeper enable.
  uint8_t flags = this->current_interaction_flags_;
  if (settings.length() == 1 || settings.length() == 2) {
    bool ok = true;
    for (char c : settings) {
      if (!std::isxdigit(static_cast<unsigned char>(c))) {
        ok = false;
        break;
      }
    }
    if (ok) {
      flags = static_cast<uint8_t>(strtol(settings.c_str(), nullptr, 16) & 0x07);
    }
  } else if (settings.length() >= 4 && is_hex_pair(settings.c_str())) {
    // Allow callers passing a 4-hex-char result[7] mask (e.g. "060f"): extract bits 1, 3, 4.
    int b0 = parse_hex_byte(settings.c_str());
    flags = static_cast<uint8_t>(((b0 & 0x02) ? 0x01 : 0) | ((b0 & 0x08) ? 0x02 : 0) | ((b0 & 0x10) ? 0x04 : 0));
  }
  this->current_interaction_flags_ = flags;
  this->current_led_sec_ = led_sec;
  this->current_lid_sec_ = lid_sec;
  this->current_alarm_sec_ = alarm_sec;

  char cmd[64];
  snprintf(cmd, sizeof(cmd), "down set_interaction \"%x,%x,%x,%x\"\r",
           flags, led_sec, lid_sec, alarm_sec);
  ESP_LOGI(TAG, "Setting interaction: %s", cmd);
  this->queue_command(cmd);
  this->queue_command("down get_prop \"all\"\r");
}

void ChunmiCooker::set_led_timeout(uint8_t sec) {
  char flags_hex[4];
  snprintf(flags_hex, sizeof(flags_hex), "%x", this->current_interaction_flags_);
  this->set_interaction(flags_hex, sec, this->current_lid_sec_, this->current_alarm_sec_);
}

void ChunmiCooker::set_lid_warning_timeout(uint8_t sec) {
  char flags_hex[4];
  snprintf(flags_hex, sizeof(flags_hex), "%x", this->current_interaction_flags_);
  this->set_interaction(flags_hex, this->current_led_sec_, sec, this->current_alarm_sec_);
}

void ChunmiCooker::set_alarm_delay(uint8_t sec) {
  char flags_hex[4];
  snprintf(flags_hex, sizeof(flags_hex), "%x", this->current_interaction_flags_);
  this->set_interaction(flags_hex, this->current_led_sec_, this->current_lid_sec_, sec);
}

void ChunmiCooker::start_favorite() {
  if (this->favorite_raw_.empty()) {
    ESP_LOGW(TAG, "Cannot start favorite: No favorite profile received from MCU yet");
    return;
  }
  ESP_LOGI(TAG, "Starting stored favorite recipe: %s", this->favorite_raw_.c_str());
  const MenuEntry *entry = find_menu_by_id(this->favorite_raw_);
  if (entry != nullptr && strcmp(entry->id, "0107") == 0) {
    this->start_hotpot();
  } else if (entry != nullptr && entry->profile != nullptr) {
    this->start_profile(load_profile(entry->profile));
  } else {
    this->queue_command("down set_start \"" + this->favorite_raw_ + "\"\r");
    this->queue_command("down get_prop \"all\"\r");
  }
}

void ChunmiCooker::send_raw_command(const std::string &cmd) {
  std::string full_cmd = cmd;
  if (full_cmd.rfind("down ", 0) != 0) {
    full_cmd = "down " + full_cmd;
  }
  if (full_cmd.empty() || full_cmd.back() != '\r') {
    full_cmd += '\r';
  }
  ESP_LOGI(TAG, "Queueing raw command: %s", full_cmd.c_str());
  this->queue_command(full_cmd);
}

void ChunmiCooker::request_temp_history() {
  this->queue_command("down get_temp_history\r");
}

void ChunmiCooker::setup() {
  ESP_LOGCONFIG(TAG, "Setting up Chunmi Cooker UART interface...");
  this->rx_buffer_.reserve(1024);

  if (this->pot_present_binary_sensor_ != nullptr) {
    this->pot_present_binary_sensor_->publish_state(true);
  }
  if (this->error_binary_sensor_ != nullptr) {
    this->error_binary_sensor_->publish_state(false);
  }
  if (this->auto_keep_warm_binary_sensor_ != nullptr) {
    this->auto_keep_warm_binary_sensor_->publish_state(true);
  }
  if (this->last_button_text_sensor_ != nullptr) {
    this->last_button_text_sensor_->publish_state("None");
  }
  if (this->last_event_text_sensor_ != nullptr) {
    this->last_event_text_sensor_->publish_state("None");
  }
  if (this->error_text_sensor_ != nullptr) {
    this->error_text_sensor_->publish_state("None");
  }

  // Queue initial network status announcement to host MCU
  this->set_network_state("local");
}

void ChunmiCooker::dump_config() {
  ESP_LOGCONFIG(TAG, "Chunmi Cooker Component:");
  LOG_SENSOR("  ", "Temperature Sensor:", this->temperature_sensor_);
  LOG_SENSOR("  ", "Lid Temperature Sensor:", this->lid_temperature_sensor_);
  LOG_SENSOR("  ", "Remaining Time Sensor:", this->remaining_time_sensor_);
  LOG_SENSOR("  ", "Duration Sensor:", this->duration_sensor_);
  LOG_SENSOR("  ", "Delay Time Sensor:", this->delay_time_sensor_);
  LOG_TEXT_SENSOR("  ", "Mode Text Sensor:", this->mode_text_sensor_);
  LOG_TEXT_SENSOR("  ", "Stage Text Sensor:", this->stage_text_sensor_);
  LOG_TEXT_SENSOR("  ", "Menu Text Sensor:", this->menu_text_sensor_);
  LOG_TEXT_SENSOR("  ", "Last Button Text Sensor:", this->last_button_text_sensor_);
  LOG_TEXT_SENSOR("  ", "Last Event Text Sensor:", this->last_event_text_sensor_);
  LOG_TEXT_SENSOR("  ", "Error Text Sensor:", this->error_text_sensor_);
  LOG_TEXT_SENSOR("  ", "Favorite Text Sensor:", this->favorite_text_sensor_);
  LOG_TEXT_SENSOR("  ", "MCU Version Text Sensor:", this->mcu_version_text_sensor_);
  LOG_TEXT_SENSOR("  ", "Hardware Version Text Sensor:", this->hardware_version_text_sensor_);
  LOG_BINARY_SENSOR("  ", "Pot Present Binary Sensor:", this->pot_present_binary_sensor_);
  LOG_BINARY_SENSOR("  ", "Error Binary Sensor:", this->error_binary_sensor_);
  LOG_BINARY_SENSOR("  ", "Auto Keep Warm Binary Sensor:", this->auto_keep_warm_binary_sensor_);
  LOG_SELECT("  ", "Menu Select:", this->menu_select_);
}

void ChunmiCooker::update() {
  // result[11] bytes 14 & 15 carry live bottom pan and top lid NTC temperatures in all modes,
  // so get_temp_history no longer needs to be polled periodically during cooking.
  this->queue_command("down get_prop \"all\"\r");
}

void ChunmiCooker::loop() {
  // Cap UART bytes processed per loop() iteration so Wi-Fi/OTA/watchdog stay responsive.
  size_t processed = 0;
  while (this->available() && processed < 128) {
    char c = this->read();
    processed++;
    if (c == '\r' || c == '\n') {
      if (!this->rx_buffer_.empty()) {
        this->handle_line_(this->rx_buffer_);
        this->rx_buffer_.clear();
      }
    } else {
      if (this->rx_buffer_.length() < 1024) {
        this->rx_buffer_.push_back(c);
      } else {
        ESP_LOGW(TAG, "UART RX buffer overflow, discarding %zu bytes", this->rx_buffer_.length());
        this->rx_buffer_.clear();
      }
    }
  }

  uint32_t now = millis();
  if (this->hotpot_apply_pending_ &&
      static_cast<int32_t>(now - this->hotpot_apply_due_ms_) >= 0) {
    this->hotpot_apply_pending_ = false;
    if (this->is_running_ && this->menu_text_sensor_ != nullptr &&
        this->menu_text_sensor_->state == "Hotpot") {
      this->hotpot_restart_remaining_ =
          (this->last_remaining_ >= 1.0f && this->last_remaining_ <= 240.0f)
              ? static_cast<uint16_t>(this->last_remaining_)
              : 120;
      this->hotpot_restart_waiting_ = true;
      this->hotpot_restart_sent_ms_ = now;
      ESP_LOGI(TAG,
               "Applying Hotpot settings (target=%u C, IH=%u/%us) via restart (%u min remaining)",
               this->hotpot_temp_, this->hotpot_ih_duty_, this->hotpot_ih_period_,
               this->hotpot_restart_remaining_);
      this->queue_command("down set_func \"end02\"\r");
      this->queue_command("down get_prop \"all\"\r");
    }
  }
  if (this->hotpot_restart_waiting_ &&
      static_cast<uint32_t>(now - this->hotpot_restart_sent_ms_) >= 5000) {
    ESP_LOGW(TAG, "Timed out waiting for MCU to stop before applying new Hotpot settings");
    this->hotpot_restart_waiting_ = false;
  }
}

void ChunmiCooker::handle_line_(const std::string &line) {
  if (line == "get_down") {
    if (!this->command_queue_.empty()) {
      std::string cmd = this->command_queue_.front();
      this->command_queue_.pop();
      if (cmd.find("get_prop") != std::string::npos || cmd.find("get_temp_history") != std::string::npos) {
        ESP_LOGV(TAG, "Dispatching poll command: %s", cmd.c_str());
      } else {
        ESP_LOGI(TAG, "Dispatching command: %s", cmd.c_str());
      }
      this->write_str(cmd.c_str());
    } else {
      this->write_str("down none\r");
    }
    return;
  }

  ESP_LOGV(TAG, "MCU RX: %s", line.c_str());

  if (this->raw_status_text_sensor_ != nullptr &&
      (!this->raw_status_text_sensor_->has_state() || this->raw_status_text_sensor_->state != line)) {
    this->raw_status_text_sensor_->publish_state(line);
  }

  if (line.rfind("result \"", 0) == 0 || line.rfind("result ", 0) == 0) {
    if (line.find(',') != std::string::npos) {
      size_t space_idx = line.find(' ');
      std::string payload = line.substr(space_idx + 1);
      std::string json_str = "{\"result\":[" + payload + "]}";
      this->parse_json_result_(json_str);
    } else {
      // Single scalar result or hex stream, e.g. result "0" or result "161515..." (temperature history)
      size_t first = line.find('"');
      std::string val;
      if (first != std::string::npos) {
        size_t last = line.rfind('"');
        if (last != std::string::npos && last > first) {
          val = line.substr(first + 1, last - first - 1);
        } else {
          // MCU response for get_temp_history does not have a closing quote
          val = line.substr(first + 1);
        }
      } else {
        // No quotes present
        size_t space_idx = line.find(' ');
        val = (space_idx != std::string::npos) ? line.substr(space_idx + 1) : "";
      }

      // Trim trailing whitespace, \r, \n, or stray quotes
      while (!val.empty() && (val.back() == '\r' || val.back() == '\n' || val.back() == ' ' || val.back() == '"')) {
        val.pop_back();
      }

      if (val.length() >= 2 && val.length() % 2 == 0) {
        bool is_hex = true;
        for (char c : val) {
          if (!std::isxdigit(static_cast<unsigned char>(c))) { is_hex = false; break; }
        }
        if (is_hex && val.length() > 2) {
          // Temperature history hex stream:
          // Walk backwards in 2-char hex chunks to find the most recent valid temperature in °C.
          // Note: 0xAA (170) is used by the MCU as a cooking stage transition delimiter and must be skipped.
          for (int i = (int)val.length() - 2; i >= 0; i -= 2) {
            std::string byte_hex = val.substr(i, 2);
            int temp_c = strtol(byte_hex.c_str(), nullptr, 16);
            if (temp_c == 0xAA) {
              continue; // Skip stage transition marker
            }
            if (temp_c > 0 && temp_c <= 150) {
              if (this->temperature_sensor_ != nullptr) {
                if (!this->temperature_sensor_->has_state() || this->temperature_sensor_->state != temp_c) {
                  ESP_LOGD(TAG, "Cooking temperature history update: %d°C (points: %zu)", temp_c, val.length() / 2);
                } else {
                  ESP_LOGV(TAG, "Cooking temperature steady: %d°C (points: %zu)", temp_c, val.length() / 2);
                }
                this->temperature_sensor_->publish_state(temp_c);
              }
              break;
            }
          }
        }
      }
      ESP_LOGV(TAG, "MCU Command Acknowledged: %s", line.c_str());
    }
  } else if (line.rfind("{\"result\":", 0) == 0 || line.rfind("{\"id\":", 0) == 0) {
    this->parse_json_result_(line);
  } else if (line.rfind("event ", 0) == 0) {
    this->handle_event_(line);
  } else if (line.rfind("props ", 0) == 0) {
    this->handle_props_(line);
  } else if (line == "restore" || line == "factory") {
    ESP_LOGW(TAG, "Host MCU requested Wi-Fi reset (%s) -> Rebooting...", line.c_str());
    if (this->last_button_text_sensor_ != nullptr) {
      this->last_button_text_sensor_->publish_state("Wi-Fi Reset");
    }
    if (this->last_event_text_sensor_ != nullptr) {
      this->last_event_text_sensor_->publish_state("Wi-Fi Reset");
    }
    this->set_network_state("unprov");
    App.safe_reboot();
  } else if (line == "menuchange") {
    ESP_LOGI(TAG, "Cooker menu changed on hardware lid");
    if (this->last_event_text_sensor_ != nullptr) {
      this->last_event_text_sensor_->publish_state("Menu Changed");
    }
    this->queue_command("down get_prop \"all\"\r");
  } else if (line == "reboot") {
    ESP_LOGW(TAG, "Host MCU rebooted, re-sending local network sync");
    if (this->last_event_text_sensor_ != nullptr) {
      this->last_event_text_sensor_->publish_state("MCU Reboot");
    }
    this->set_network_state("local");
    this->queue_command("down get_prop \"all\"\r");
  } else if (line.find("model chunmi.cooker.normal2") != std::string::npos) {
    ESP_LOGI(TAG, "Host MCU confirmed model: %s", line.c_str());
    this->handshake_done_ = true;
  } else if (line.rfind("mcu_version ", 0) == 0) {
    std::string ver = line.substr(12);
    ESP_LOGI(TAG, "Host MCU version: %s", ver.c_str());
    if (this->mcu_version_text_sensor_ != nullptr) {
      this->mcu_version_text_sensor_->publish_state(ver);
    }
  } else if (line.rfind("result ", 0) == 0 || line == "ok") {
    ESP_LOGD(TAG, "Command acknowledged by MCU: %s", line.c_str());
  } else if (line == "error") {
    ESP_LOGW(TAG, "MCU rejected command with error");
  }
}

static std::string decode_stage_name(const std::string &stage_str, const std::string &menu_hex) {
  if (stage_str == "null" || stage_str.empty()) {
    return "Idle";
  }
  if (stage_str == "precook") {
    return "Delayed Start";
  }
  if (stage_str == "cooktime") {
    return "Setting Cook Time";
  }
  if (stage_str == "clocktime") {
    return "Setting Clock";
  }
  if (is_decimal_code(stage_str)) {
    return "Error";
  }
  if (stage_str.length() >= 2 && is_hex_pair(stage_str.c_str())) {
    int stage_id = parse_hex_byte(stage_str.c_str());
    bool is_rice = (menu_hex == "0001" || menu_hex == "0002" || menu_hex == "0105" || menu_hex == "0106");
    switch (stage_id) {
      case 0x00: return "Preheating";
      case 0x01: return is_rice ? "Water Absorption" : "Heating";
      case 0x02:
      case 0x05:
      case 0x07: return "Boiling";
      case 0x03: return is_rice ? "Gelatinization" : "Heating / Cooking";
      case 0x04: return is_rice ? "Braising" : "Simmering";
      case 0x08: return is_rice ? "Flavor Development" : "Holding";
      case 0x0a: return is_rice ? "High-Temp Gelatinization" : "High Heat";
      case 0x10:
      case 0x11:
      case 0x12: return "Finished";
      default: return "Cooking";
    }
  }
  return "Cooking";
}

static std::string decode_menu_name(const std::string &menu_hex) {
  const MenuEntry *entry = find_menu_by_id(menu_hex);
  if (entry != nullptr) {
    return entry->name;
  }
  return "Custom (" + menu_hex + ")";
}

void ChunmiCooker::parse_json_result_(const std::string &json_str) {
  esphome::json::parse_json(json_str, [this](JsonObject doc) -> bool {
    JsonArray result = doc["result"];
    if (result.isNull() || result.size() < 7) {
      ESP_LOGD(TAG, "JSON does not contain expected status array");
      return false;
    }

  // Index 0: Operation Mode (func)
  // Disassembly (0x49d2..0x4a9e): MCU emits waiting, running, precook, autokeepwarm, set01, set02, set03.
  // It never emits "error" here; errors come from decimal result[2] (0x1000036c != 0) or event * lines.
  const char *func_str = result[0];
  std::string cur_mode = func_str ? func_str : "null";
  if (func_str != nullptr) {
    this->is_running_ = (cur_mode == "running");
    if (this->mode_text_sensor_ != nullptr &&
        (!this->mode_text_sensor_->has_state() || this->mode_text_sensor_->state != cur_mode)) {
      this->mode_text_sensor_->publish_state(cur_mode);
    }
    if (cur_mode == "waiting" && cur_mode != this->last_mode_ && this->has_fault_event_) {
      this->has_fault_event_ = false;
    }
    if (cur_mode == "waiting" && this->hotpot_restart_waiting_) {
      this->hotpot_restart_waiting_ = false;
      ESP_LOGI(TAG, "MCU stopped; restarting Hotpot at target=%u C (IH=%u/%us, %u min remaining)",
               this->hotpot_temp_, this->hotpot_ih_duty_, this->hotpot_ih_period_,
               this->hotpot_restart_remaining_);
      this->start_profile(
          this->build_hotpot_profile_(this->hotpot_temp_, this->hotpot_restart_remaining_));
    }
  }

  // Index 1: Menu profile ID
  const char *menu_str = result[1];
  std::string menu_hex = menu_str ? menu_str : "";
  if (menu_str != nullptr) {
    std::string menu_name = decode_menu_name(menu_hex);
    if (this->menu_text_sensor_ != nullptr &&
        (!this->menu_text_sensor_->has_state() || this->menu_text_sensor_->state != menu_name)) {
      this->menu_text_sensor_->publish_state(menu_name);
    }
    if (this->menu_select_ != nullptr &&
        this->menu_select_->has_option(menu_name) &&
        (!this->menu_select_->has_state() || this->menu_select_->current_option() != menu_name)) {
      this->menu_select_->publish_state(menu_name);
    }
  }

  // Index 2: Cooking Stage (or decimal fault code when 0x1000036c != 0)
  const char *stage_str = result[2];
  std::string cur_stage = "null";
  bool is_stage_err = false;
  if (stage_str != nullptr) {
    std::string s = stage_str;
    is_stage_err = is_decimal_code(s);
    cur_stage = decode_stage_name(s, menu_hex);
    if (this->stage_text_sensor_ != nullptr &&
        (!this->stage_text_sensor_->has_state() || this->stage_text_sensor_->state != cur_stage)) {
      this->stage_text_sensor_->publish_state(cur_stage);
    }
    bool is_err = is_stage_err || this->has_fault_event_;
    if (this->error_binary_sensor_ != nullptr &&
        (!this->error_binary_sensor_->has_state() || this->error_binary_sensor_->state != is_err)) {
      this->error_binary_sensor_->publish_state(is_err);
    }
    if (this->error_text_sensor_ != nullptr) {
      if (is_stage_err) {
        std::string err_desc = "MCU Error Code " + s;
        if (!this->error_text_sensor_->has_state() || this->error_text_sensor_->state != err_desc) {
          this->error_text_sensor_->publish_state(err_desc);
        }
      } else if (!this->has_fault_event_ &&
                 this->error_text_sensor_->has_state() && this->error_text_sensor_->state != "None") {
        this->error_text_sensor_->publish_state("None");
      }
    }
    if (!is_err && this->pot_present_binary_sensor_ != nullptr &&
        (!this->pot_present_binary_sensor_->has_state() || !this->pot_present_binary_sensor_->state)) {
      this->pot_present_binary_sensor_->publish_state(true);
    }
  }

  // Index 11: Custom block (32 hex chars / 16 bytes).
  // Disassembly (0x4f16..0x4f2e): byte 14 ([28..29]) is live bottom pan NTC (°C, 0x100003c8),
  // byte 15 ([30..31]) is live top lid NTC (°C, 0x100003ca) in ALL modes.
  bool got_live_bottom_temp = false;
  if (result.size() > 11) {
    const char *custom_str = result[11];
    if (custom_str != nullptr && strlen(custom_str) == 32 &&
        is_hex_pair(custom_str + 28) && is_hex_pair(custom_str + 30)) {
      int bottom_c = parse_hex_byte(custom_str + 28);
      int lid_c = parse_hex_byte(custom_str + 30);
      if (bottom_c >= 0 && bottom_c <= 220) {
        got_live_bottom_temp = true;
        if (this->temperature_sensor_ != nullptr &&
            (!this->temperature_sensor_->has_state() || this->temperature_sensor_->state != bottom_c)) {
          this->temperature_sensor_->publish_state(bottom_c);
        }
      }
      if (lid_c >= 0 && lid_c <= 220 && this->lid_temperature_sensor_ != nullptr &&
          (!this->lid_temperature_sensor_->has_state() || this->lid_temperature_sensor_->state != lid_c)) {
        this->lid_temperature_sensor_->publish_state(lid_c);
      }
    }
  }

  // Index 3: Fallback ambient temperature in °C when idle (decimal string) if result[11] unavailable
  const char *temp_str = result[3];
  if (!got_live_bottom_temp && temp_str != nullptr && this->temperature_sensor_ != nullptr) {
    std::string t_str = temp_str;
    if (is_decimal_code(t_str)) {
      float temp_val = strtof(t_str.c_str(), nullptr);
      if (!this->temperature_sensor_->has_state() || this->temperature_sensor_->state != temp_val) {
        this->temperature_sensor_->publish_state(temp_val);
      }
    }
  }

  // Index 4: Remaining Time in minutes
  const char *t_func_str = result[4];
  if (t_func_str != nullptr && this->remaining_time_sensor_ != nullptr) {
    float rem_val = strtof(t_func_str, nullptr);
    if (!this->remaining_time_sensor_->has_state() || this->remaining_time_sensor_->state != rem_val) {
      this->remaining_time_sensor_->publish_state(rem_val);
    }
  }

  // Index 5: Delay / Scheduled Start (t_precook)
  if (result.size() > 5) {
    const char *t_precook_str = result[5];
    if (t_precook_str != nullptr && this->delay_time_sensor_ != nullptr) {
      float delay_val = strtof(t_precook_str, nullptr);
      float final_delay = delay_val >= 0 ? delay_val : 0.0f;
      if (!this->delay_time_sensor_->has_state() || this->delay_time_sensor_->state != final_delay) {
        this->delay_time_sensor_->publish_state(final_delay);
      }
    }
  }

  // Index 6: Duration in minutes
  const char *t_cook_str = result[6];
  if (t_cook_str != nullptr && this->duration_sensor_ != nullptr) {
    float dur_val = strtof(t_cook_str, nullptr);
    if (!this->duration_sensor_->has_state() || this->duration_sensor_->state != dur_val) {
      this->duration_sensor_->publish_state(dur_val);
    }
  }

  // Index 7: Settings bitmask (e.g. "060f")
  if (result.size() > 7) {
    const char *setting_str = result[7];
    if (setting_str != nullptr && strlen(setting_str) >= 2 && is_hex_pair(setting_str)) {
      this->current_settings_ = setting_str;
      int b0 = parse_hex_byte(setting_str);
      bool akw = (b0 & 0x04) != 0;
      this->current_interaction_flags_ = static_cast<uint8_t>(
          ((b0 & 0x02) ? 0x01 : 0) | ((b0 & 0x08) ? 0x02 : 0) | ((b0 & 0x10) ? 0x04 : 0));
      if (this->auto_keep_warm_binary_sensor_ != nullptr &&
          (!this->auto_keep_warm_binary_sensor_->has_state() || this->auto_keep_warm_binary_sensor_->state != akw)) {
        this->auto_keep_warm_binary_sensor_->publish_state(akw);
      }
    }
  }

  // Index 8: Delay / Interaction Timeouts (e.g. "050415")
  if (result.size() > 8) {
    const char *delay_str = result[8];
    if (delay_str != nullptr && strlen(delay_str) >= 6 &&
        is_hex_pair(delay_str) && is_hex_pair(delay_str + 2) && is_hex_pair(delay_str + 4)) {
      this->current_led_sec_ = static_cast<uint8_t>(parse_hex_byte(delay_str));
      this->current_lid_sec_ = static_cast<uint8_t>(parse_hex_byte(delay_str + 2));
      this->current_alarm_sec_ = static_cast<uint8_t>(parse_hex_byte(delay_str + 4));
    }
  }

  // Index 9: Hardware and Firmware Version (e.g. "0003001a")
  if (result.size() > 9) {
    const char *ver_str = result[9];
    if (ver_str != nullptr && strlen(ver_str) == 8) {
      char hw_hex[5] = {ver_str[0], ver_str[1], ver_str[2], ver_str[3], '\0'};
      char fw_hex[5] = {ver_str[4], ver_str[5], ver_str[6], ver_str[7], '\0'};
      int hw_ver = strtol(hw_hex, nullptr, 16);
      int fw_ver = strtol(fw_hex, nullptr, 16);
      if (this->hardware_version_text_sensor_ != nullptr) {
        char buf[16];
        snprintf(buf, sizeof(buf), "v%d", hw_ver);
        if (!this->hardware_version_text_sensor_->has_state() || this->hardware_version_text_sensor_->state != buf) {
          this->hardware_version_text_sensor_->publish_state(buf);
        }
      }
      if (this->mcu_version_text_sensor_ != nullptr) {
        char buf[16];
        snprintf(buf, sizeof(buf), "v%d", fw_ver);
        if (!this->mcu_version_text_sensor_->has_state() || this->mcu_version_text_sensor_->state != buf) {
          this->mcu_version_text_sensor_->publish_state(buf);
        }
      }
    }
  }

  // Index 10: Stored Favorite Profile ID (e.g. "0103")
  if (result.size() > 10) {
    const char *fav_str = result[10];
    if (fav_str != nullptr) {
      this->favorite_raw_ = fav_str;
      std::string fav_name = decode_menu_name(fav_str);
      if (this->favorite_text_sensor_ != nullptr &&
          (!this->favorite_text_sensor_->has_state() || this->favorite_text_sensor_->state != fav_name)) {
        this->favorite_text_sensor_->publish_state(fav_name);
      }
    }
  }

  // Log only when core state transitions occur:
  float cur_remaining = t_func_str ? strtof(t_func_str, nullptr) : -1.0f;

  if (cur_mode != this->last_mode_ || cur_stage != this->last_stage_ || cur_remaining != this->last_remaining_) {
    ESP_LOGI(TAG, "Cooker Status: Mode=%s, Stage=%s, Remaining=%.0f min",
             cur_mode.c_str(), cur_stage.c_str(), cur_remaining);
    this->last_mode_ = cur_mode;
    this->last_stage_ = cur_stage;
    this->last_remaining_ = cur_remaining;
  } else {
    ESP_LOGV(TAG, "Cooker Status (polling): Mode=%s, Temp=%s, Remaining=%.0f min",
             cur_mode.c_str(), temp_str ? temp_str : "null", cur_remaining);
  }
  return true;
  });
}

static std::string format_runstatus_event(const std::string &status) {
  if (status.rfind("notice_", 0) == 0) {
    // Format: notice_<recipe 8 hex><remaining 4 hex><stage 4 hex><notice_code 2 hex><param 2 hex><param 2 hex>
    // e.g., notice_000002e100220080030000
    if (status.length() >= 7 + 18) {
      std::string code = status.substr(7 + 16, 2);
      if (code == "01") return "Add Ingredient Notice";
      if (code == "02") return "Stir Notice";
      if (code == "03") return "Lid Opened";
      if (code == "04") return "Close Lid Reminder";
      if (code == "06") return "Steam Valve Notice";
      if (code == "07") return "Pressure Notice";
      return "Notice (Code " + code + ")";
    }
    return "Lid Open Notice";
  }
  if (status.rfind("fire_", 0) == 0) {
    return "Heating Active";
  }
  if (status.rfind("start_", 0) == 0 || status.rfind("startp_", 0) == 0) {
    return "Cooking Started";
  }
  if (status.rfind("cancel_", 0) == 0) {
    return "Cooking Cancelled";
  }
  if (status.rfind("pause_", 0) == 0) {
    return "Cooking Paused";
  }
  if (status.rfind("resume_", 0) == 0 || status.rfind("resumep_", 0) == 0) {
    return "Cooking Resumed";
  }
  if (status.rfind("finish_", 0) == 0 || status.rfind("finisha_", 0) == 0) {
    return "Cooking Finished";
  }
  if (status.rfind("menu_", 0) == 0 || status.rfind("menuf_", 0) == 0) {
    return "Menu Selected";
  }
  if (status.rfind("cooking_", 0) == 0) {
    return "Cooking";
  }
  return status;
}

void ChunmiCooker::handle_event_(const std::string &event_str) {
  ESP_LOGW(TAG, "MCU Alarm/Event: %s", event_str.c_str());

  std::string event_desc = event_str;

  if (event_str.find("event nopan") != std::string::npos) {
    ESP_LOGW(TAG, "Inner cooking pot removed!");
    event_desc = "Inner Pot Removed";
    if (this->pot_present_binary_sensor_ != nullptr) {
      this->pot_present_binary_sensor_->publish_state(false);
    }
  } else if (event_str.find("event riceready") != std::string::npos) {
    ESP_LOGI(TAG, "Rice ready / Cooking finished!");
    event_desc = "Cooking Finished";
    if (this->stage_text_sensor_ != nullptr) {
      this->stage_text_sensor_->publish_state("Finished");
    }
    this->queue_command("down get_prop \"all\"\r");
  } else if (event_str.find("sensorbad") != std::string::npos ||
             event_str.find("sensorhigh") != std::string::npos ||
             event_str.find("protection") != std::string::npos ||
             event_str.find("wirebroken") != std::string::npos) {
    ESP_LOGE(TAG, "Hardware fault event: %s", event_str.c_str());
    this->has_fault_event_ = true;
    if (this->error_binary_sensor_ != nullptr) {
      this->error_binary_sensor_->publish_state(true);
    }
    std::string err_desc;
    if (event_str.find("bottomsensorbad") != std::string::npos) {
      err_desc = "Bottom Sensor Fault";
    } else if (event_str.find("topsensorbad") != std::string::npos) {
      err_desc = "Top Lid Sensor Fault";
    } else if (event_str.find("igbtsensorbad") != std::string::npos) {
      err_desc = "IGBT Sensor Fault";
    } else if (event_str.find("botsensorhigh") != std::string::npos) {
      err_desc = "Bottom Overheat";
    } else if (event_str.find("topsensorhigh") != std::string::npos) {
      err_desc = "Top Lid Overheat";
    } else if (event_str.find("igbtsensorhigh") != std::string::npos) {
      err_desc = "IGBT Overheat";
    } else if (event_str.find("hvprotection") != std::string::npos) {
      err_desc = "High Voltage Protection";
    } else if (event_str.find("lvprotection") != std::string::npos) {
      err_desc = "Low Voltage Protection";
    } else if (event_str.find("wirebroken") != std::string::npos) {
      err_desc = "Sensor/Coil Wire Broken";
    } else {
      err_desc = event_str;
    }
    event_desc = err_desc;
    if (this->error_text_sensor_ != nullptr) {
      this->error_text_sensor_->publish_state(err_desc);
    }
  }

  if (this->last_event_text_sensor_ != nullptr) {
    this->last_event_text_sensor_->publish_state(event_desc);
  }
}

void ChunmiCooker::handle_props_(const std::string &props_str) {
  ESP_LOGI(TAG, "MCU Property update: %s", props_str.c_str());

  if (props_str.rfind("props button_pressed \"", 0) == 0) {
    size_t first = props_str.find('"');
    size_t last = props_str.rfind('"');
    if (first != std::string::npos && last != std::string::npos && last > first) {
      std::string btn = props_str.substr(first + 1, last - first - 1);
      ESP_LOGI(TAG, "Cooker Button Pressed: %s", btn.c_str());
      std::string btn_name = btn;
      if (btn == "start") btn_name = "Start";
      else if (btn == "cancel") {
        btn_name = "Cancel";
        this->clear_hotpot_pending_();
      } else if (btn == "select") btn_name = "Select";
      else if (btn == "timer") btn_name = "Timer";

      if (this->last_button_text_sensor_ != nullptr) {
        this->last_button_text_sensor_->publish_state(btn_name);
      }
      if (this->last_event_text_sensor_ != nullptr) {
        this->last_event_text_sensor_->publish_state("Button: " + btn_name);
      }
      this->queue_command("down get_prop \"all\"\r");
    }
  } else if (props_str.rfind("props runstatus \"", 0) == 0) {
    size_t first = props_str.find('"');
    size_t last = props_str.rfind('"');
    if (first != std::string::npos && last != std::string::npos && last > first) {
      std::string status = props_str.substr(first + 1, last - first - 1);
      ESP_LOGI(TAG, "Cooker Runstatus Update: %s", status.c_str());
      if (this->last_event_text_sensor_ != nullptr) {
        this->last_event_text_sensor_->publish_state(format_runstatus_event(status));
      }
      this->queue_command("down get_prop \"all\"\r");
    }
  } else if (props_str.rfind("props work_status \"", 0) == 0) {
    size_t first = props_str.find('"');
    size_t last = props_str.rfind('"');
    if (first != std::string::npos && last != std::string::npos && last > first) {
      std::string ws = props_str.substr(first + 1, last - first - 1);
      ESP_LOGI(TAG, "Cooker Work Status Update: %s", ws.c_str());
      this->queue_command("down get_prop \"all\"\r");
    }
  }
}

static bool is_hex_pair(const char *p) {
  return std::isxdigit(static_cast<unsigned char>(p[0])) &&
         std::isxdigit(static_cast<unsigned char>(p[1]));
}

static int parse_hex_byte(const char *p) {
  char hex[3] = {p[0], p[1], '\0'};
  return static_cast<int>(strtol(hex, nullptr, 16));
}

static bool is_decimal_code(const std::string &s) {
  if (s.empty() || s.length() > 3) {
    return false;
  }
  for (char c : s) {
    if (!std::isdigit(static_cast<unsigned char>(c))) {
      return false;
    }
  }
  return true;
}

}  // namespace chunmi_cooker
static bool is_hex_pair(const char *p) {
  return std::isxdigit(static_cast<unsigned char>(p[0])) &&
         std::isxdigit(static_cast<unsigned char>(p[1]));
}

static int parse_hex_byte(const char *p) {
  char hex[3] = {p[0], p[1], '\0'};
  return static_cast<int>(strtol(hex, nullptr, 16));
}

static bool is_decimal_code(const std::string &s) {
  if (s.empty() || s.length() > 3) {
    return false;
  }
  for (char c : s) {
    if (!std::isdigit(static_cast<unsigned char>(c))) {
      return false;
    }
  }
  return true;
}

}  // namespace esphome

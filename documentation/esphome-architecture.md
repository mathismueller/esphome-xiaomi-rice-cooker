# ESPHome Implementation Architecture: `chunmi_cooker`

This document details the software architecture, component model, safety invariants, and Home Assistant entity mapping for the custom ESPHome component (`chunmi_cooker`) targeting the Xiaomi IH Rice Cooker (`IHFB01CM`).

---

## 1. Architectural Principles

1. **Strict Local Control**: All network interactions occur locally via ESPHome Native API or web interface; zero cloud dependencies.
2. **Read-First / Safety-Guarded Control**: The component respects the physical partition between IoT and appliance safety. It interacts with the cooker exclusively through high-level protocol commands (`set_start`, `set_menu`, `set_func`).
3. **Fail-Safe Operation**: If the ESP8285 crashes, boots into safe mode, or loses Wi-Fi connection, the host MCU's cooking cycle is unaffected.
4. **Asynchronous Command Queue**: Dispatches outgoing commands cleanly on incoming `get_down` ticks from the MCU without buffer collisions.

---

## 2. Component File Layout

The component is located under `components/chunmi_cooker/`:

```
components/chunmi_cooker/
├── __init__.py               # Core Python schema, UART device registration, ESPHome actions
├── chunmi_cooker.h           # C++ header: ChunmiCooker class, states, profiles, buttons, select
├── chunmi_cooker.cpp         # C++ implementation: UART loop, ArduinoJson parser, command queue
├── sensor.py                 # Sensors: temperature, remaining time, duration, delay time
├── text_sensor.py            # Text sensors: mode, stage, menu, last button, last event, versions
├── binary_sensor.py          # Binary sensors: pot present, error, auto keep-warm, lid open warning
├── button.py                 # Buttons: preset starters, start selected, cancel, mute, ack, refresh
└── select.py                 # Select: bidirectional menu profile picker
```

---

## 3. C++ Component Class Architecture

```mermaid
classDiagram
    class Component {
        +setup()
        +loop()
    }
    class PollingComponent {
        +update()
    }
    class UARTDevice {
        +write_str()
        +available()
        +read()
    }
    class ChunmiCooker {
        -std::queue~string~ command_queue_
        -std::string rx_buffer_
        -bool handshake_done_
        -bool is_running_
        +update()
        +loop()
        +queue_command(cmd)
        +start_profile(profile)
        +set_menu_profile(profile)
        +select_menu_by_name(name)
        +start_selected_menu()
        +cancel()
        +set_lid_temperature_sensor(s)
        +mute()
        +refresh()
        -handle_line_(line)
        -parse_json_result_(json_str)
        -handle_event_(event_str)
        -handle_props_(props_str)
    }

    Component <|-- PollingComponent
    PollingComponent <|-- ChunmiCooker
    UARTDevice <|-- ChunmiCooker
```

### 3.1 Lifecycle & Execution Loop
- **`setup()`**:
  - Initializes all entity states to known defaults.
  - Queues initial network status announcement: `down MIIO_net_change local\r`.
- **`update()` (Polling Interval, 3s)**:
  - Queues status query: `down get_prop "all"\r` (which carries live bottom pan & top lid NTC temperatures in `result[11]` bytes 14–15 in all modes; `get_temp_history` is no longer polled periodically).
- **`loop()` (Every ESPHome cycle)**:
  - Drains up to 128 bytes per cycle from the UART receive FIFO into `rx_buffer_` (capacity 1024 bytes) so Wi-Fi/OTA/watchdog stay responsive.
  - Splits incoming data on `\r\n` line delimiters.
  - Passes complete lines to `handle_line_()`.
  - On receiving `get_down`, pops the next command from `command_queue_` and transmits it, or sends `down none\r`.

---

## 4. Home Assistant Entity Model

| Entity Category | Entity Name | Type | Source / Action | Description |
| :--- | :--- | :--- | :--- | :--- |
| **Status** | Mode | `text_sensor` | Status Index 0 (`func`) | `waiting`, `running`, `precook`, `autokeepwarm`, `set01`–`set03` (note: MCU never emits `error` here; errors arrive via `result[2]` decimal codes and `event *` lines) |
| **Status** | Stage | `text_sensor` | Status Index 2 (`stage`) | Current cooking phase (e.g. `Idle`, `Boiling`, `Braising`, `Finished`) |
| **Status** | Menu | `text_sensor` | Status Index 1 (`menu`) | Selected recipe: `Standard Rice`, `Quick Rice`, `Porridge`, `Keep Warm`, etc. |
| **Status** | Favorite | `text_sensor` | Status Index 10 (`favorite`) | Stored favorite recipe name (e.g. `Cooking / Steam`, `0103`) |
| **Status** | Last Button | `text_sensor` | `props button_pressed` | Last pressed button (physical or virtual: `start`, `cancel`, `wifi_reset`) |
| **Status** | Last Event | `text_sensor` | `event *` lines | Most recent hardware event/alarm notification |
| **Status** | Error Description | `text_sensor` | `event *` / MCU status | Specific hardware fault description (`None`, `Bottom Sensor Fault`, etc.) |
| **Status** | Hardware Version | `text_sensor` | Status Index 9 (`version`) | Host MCU hardware revision (e.g. `v3`) |
| **Status** | MCU Version | `text_sensor` | Status Index 9 / handshake | Host MCU firmware revision (e.g. `v26`) |
| **Sensor** | Temperature | `sensor` | Status Index 11 byte 14 (fallback Index 3) | Live bottom pan NTC temperature in °C in all modes |
| **Sensor** | Lid Temperature | `sensor` | Status Index 11 byte 15 | Live top lid NTC temperature in °C in all modes |
| **Sensor** | Remaining Time | `sensor` | Status Index 4 (`t_func`) | Remaining countdown minutes |
| **Sensor** | Program Duration | `sensor` | Status Index 6 (`t_cook`) | Total profile cooking duration in minutes |
| **Sensor** | Delay Time | `sensor` | Status Index 5 (`t_precook`) | Scheduled appointment delay in minutes |
| **Binary Sensor**| Inner Pot Present | `binary_sensor` | `event nopan` / Status | `ON` when inner pot is inserted, `OFF` when removed |
| **Binary Sensor**| Error | `binary_sensor` | Status / `event *` alarms | `ON` if any safety cutoff or hardware fault is active |
| **Binary Sensor**| Auto Keep Warm | `binary_sensor` | Status Index 7 (`setting`) | Auto keep-warm enabled |
| **Select** | Menu Select | `select` | Sends `down set_menu "<profile>"\r` | Selects recipe profile without starting heating; mirrors physical menu button |
| **Control** | Cancel - Stop | `button` | Sends `down set_func "end02"\r` | Immediately cancels active cooking or warming cycle |
| **Control** | Start Selected Menu | `button` | Sends `down set_start "<profile>"\r` | Starts the currently selected menu profile |
| **Control** | Start Quick Rice | `button` | Sends `down set_start "<profile>"\r` | Starts Quick Rice (40 min) |
| **Control** | Start Standard Rice | `button` | Sends `down set_start "<profile>"\r` | Starts Standard Rice (60 min) |
| **Control** | Start Porridge | `button` | Sends `down set_start "<profile>"\r` | Starts Porridge (1h 30 min) |
| **Control** | Start Keep Warm | `button` | Sends `down set_start "<profile>"\r` | Starts Keep Warm |
| **Control** | Start Cooking | `button` | Sends `down set_start "<profile>"\r` | Starts Steaming / Cooking |
| **Control** | Start Cake | `button` | Sends `down set_start "<profile>"\r` | Starts Cake baking |
| **Control** | Start Yoghurt | `button` | Sends `down set_start "<profile>"\r` | Starts Yoghurt fermentation |
| **Control** | Start Sushi Rice (Experimental) | `button` | Sends `down set_start "<profile>"\r` | Starts 50-min Sushi Rice profile |
| **Control** | Start Express Rice (Experimental) | `button` | Sends `down set_start "<profile>"\r` | Starts 30-min Express Rice profile |
| **Control** | Hotpot Temperature | `number` | Restored template slider (`60–115 °C`, default `100 °C`) | Sets the target bottom-NTC cutoff used by `Start Hotpot`, `Start Selected Menu` (Hotpot), `start_with_duration("Hotpot", ...)`, `Start Favorite` (Hotpot), and `Set Selected as Favorite`. Changing it mid-cook triggers a 2 s debounced `end02` → `waiting` → `set_start` restart preserving remaining time |
| **Control** | Hotpot Power | `select` | Restored template select (`Gentle`, `Medium` default, `High`) | Sets the Hotpot Row 2/8 IH PWM burst duty (`Gentle` = `3/16s` / 18.8%, `Medium` = `4/16s` / 25.0%, `High` = `6/16s` / 37.5%). Uses the same 2 s debounced restart mid-cook and coalesces with temperature changes |
| **Control** | Start Hotpot | `button` | Sends `down set_start "<profile>"\r` | Starts custom Hotpot hold (`0107`, default `IH=4/16s`, `lid=0/32s`, 2h, 30m–4h adjustable, keep-warm off) using the `Hotpot Temperature` slider and `Hotpot Power` select |
| **Control** | Start Sous-Vide | `button` | Sends `down set_start "<profile>"\r` | Starts custom 60 °C Sous-Vide hold (`0108`, `IH=3/16s`, `lid=5/32s`, 2h, 30m–24h adjustable) |
| **Control** | Start Chocolate Melt | `button` | Sends `down set_start "<profile>"\r` | Starts custom 45 °C Chocolate Melt hold (`0109`, `IH=2/16s`, `lid=2/32s`, 45m, 10m–4h adjustable) |
| **Control** | Start Chocolate Temper | `button` | Sends `down set_start "<profile>"\r` | Starts custom 31 °C Chocolate Temper hold (`010A`, `IH=1/32s`, `lid=0/32s`, 2h, 15m–8h adjustable) |
| **Control** | Start Favorite | `button` | Sends `down set_start "<favorite>"\r` | Starts the stored favorite program (MCU slot 5) |
| **Control / Config** | Set Selected as Favorite | `button` | Sends `down set_menu "<profile>"\r` | Saves currently selected extended profile (`>= 0x0100`) to MCU slot 5 |
| **Control** | Mute Warnings | `button` | Sends `down set_func "nowarn"\r` | Suppresses recurring reminder beeps |
| **Control / Diagnostic** | Refresh Status | `button` | Sends `down get_prop "all"\r` | Triggers immediate status refresh |
| **Diagnostic** | Log Level | `select` | `select.logger` | Switches runtime logging level (`DEBUG` / `VERBOSE`, etc.) |
| **Diagnostic** | Raw Status | `text_sensor` | Raw UART lines (`disabled_by_default: true`) | Optional raw MCU uplink frames for debugging |

### 4.1 Home Assistant Native API Services & Actions

The ESPHome node exposes native services directly callable from Home Assistant automations or Developer Tools:

| Service / Action | Parameters | Description |
| :--- | :--- | :--- |
| `start_with_duration` | `menu` (str), `minutes` (int) | Starts an adjustable profile (by name or hex ID, e.g. `"Hotpot"` / `"0107"`) with custom duration clamped to `[min, max]` and recomputed CRC-16 |
| `start_temp_hold` | `target_temp` (int), `minutes` (int) | Starts a custom constant-temperature hold (`010B`, 20–115 °C, 1–1439 min) using the `yoghurt` hold-table template with auto-scaled IH/lid PWM bursts |
| `set_interaction` | `settings` (str), `led_sec` (int), `lid_sec` (int), `alarm_sec` (int) | Configures interaction flags (`0x01` LED timeout, `0x02` lid warning, `0x04` alarm/beeper), LED timeout, lid alarm, and buzzer delay using `down set_interaction "<flags>,<led>,<lid>,<alarm>"\r` (also accepts legacy 4-hex `result[7]` masks) |
| `set_led_timeout` | `seconds` (int) | Configures LED timeout delay in seconds while preserving other interaction settings |
| `set_lid_warning_timeout` | `seconds` (int) | Configures lid open alarm threshold in seconds |
| `set_alarm_delay` | `seconds` (int) | Configures snooze / warning repeat delay in seconds |
| `send_raw_command` | `command` (str) | Diagnostic hook to issue arbitrary ASCII frames directly to the MCU |

#### Action Invocation Examples (Home Assistant Automations & Scripts)

```yaml
# Example 1: Set display sleep timeout to 10 seconds
action: esphome.xiaomi_rice_cooker_set_led_timeout
data:
  seconds: 10

# Example 2: Update all interaction timeouts (flags "1" = LED timeout enabled)
action: esphome.xiaomi_rice_cooker_set_interaction
data:
  settings: "1"
  led_sec: 5
  lid_sec: 10
  alarm_sec: 30

# Example 3: Start Hotpot for 90 minutes (clamped to 30-240 min)
action: esphome.xiaomi_rice_cooker_start_with_duration
data:
  menu: "Hotpot"
  minutes: 90

# Example 4: Start a 58 °C sous-vide hold for 3 hours (180 min)
action: esphome.xiaomi_rice_cooker_start_temp_hold
data:
  target_temp: 58
  minutes: 180

# Example 4: Send diagnostic raw ASCII command
action: esphome.xiaomi_rice_cooker_send_raw_command
data:
  command: "down get_prop \"all\""
```

### 4.2 Home Assistant Entity Categorization
Entities are structured via native ESPHome/Home Assistant `entity_category` tags to ensure clean separation on device pages and dashboards:
1. **Primary Controls & Actions** (Default category, rendered at top):
   - Menu Select (`select.menu_select`), Start Selected Menu, Cancel - Stop.
   - Quick Start Presets (Quick Rice, Standard Rice, Porridge, Keep Warm, Cooking, Cake, Yoghurt, Hotpot, Sous-Vide, Chocolate Melt, Chocolate Temper, Sushi Rice [Experimental], Express Rice [Experimental], Start Favorite).
2. **Primary Status & Cooking Telemetry** (Default category, rendered under Sensors):
   - Remaining Time, Mode, Stage, Menu, Favorite.
   - Temperature, Lid Temperature, Inner Pot Present, Auto Keep Warm, Program Duration, Delay Time, Error.
3. **Configuration** (`entity_category: config`, grouped under Configuration card in HA):
   - Set Selected as Favorite (`button.set_selected_as_favorite`).
   - Mute Warnings (`button.mute`). *(Note: `acknowledge` remains a deprecated no-op in `button.py` for YAML compatibility and is not included in `packages/cooker.yaml`.)*
4. **Diagnostics & Debug** (`entity_category: diagnostic`, tucked under Diagnostic card in HA):
   - Last Button, Last Event, Error Description, Hardware Version, MCU Version, Refresh Status, Log Level, Raw Status (disabled by default).

---

## 5. Built-in Safety Guards

- **Autonomous Host MCU Invariants**: Inverter frequency, IGBT switching, and thermal safety cutoffs remain fully guarded within the NXP LPC11xx MCU firmware.
- **Inner Pot Interlock**: The LPC11xx MCU autonomously pauses/prohibits induction heating if `nopan` is detected.
- **Fail-Safe Disconnect**: If the ESP module hangs or loses connection, the host MCU completes its active cycle or shuts down safely according to its watchdog.

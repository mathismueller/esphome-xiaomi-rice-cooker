# Serial Protocol Specification: ESP8285 $\leftrightarrow$ LPC11xx MCU

This document specifies the serial communication protocol between the **Xiaomi MHCW03P Wi-Fi module (ESP8285)** and the **appliance host controller (NXP LPC1100 series ARM Cortex-M0 MCU)** on the Xiaomi IH Rice Cooker (`IHFB01CM` / `chunmi.cooker.normal2`).

---

## 1. Physical & Framing Layer

- **Interface**: Full-duplex asynchronous serial (UART).
- **ESP8285 Pins**: `GPIO13` (RX) and `GPIO15` (TX) via `system_uart_swap()`.
- **Baud Rate**: `115200` baud.
- **Data Bits**: 8.
- **Parity**: None (N).
- **Stop Bits**: 1.
- **Flow Control**: None.
- **Frame Delimiters**:
  - **Downlink (ESP $\rightarrow$ MCU)**: Terminated by carriage return (`\r`, ASCII `0x0D`).
  - **Uplink (MCU $\rightarrow$ ESP)**: Terminated by carriage return + line feed (`\r\n`, ASCII `0x0D 0x0A`).

---

## 2. Communication Model

The protocol combines **synchronous polling (request-response)** with **asynchronous event notifications**:

```mermaid
sequenceDiagram
    autonumber
    participant ESP as ESP8285 (ESPHome)
    participant MCU as NXP LPC11xx MCU

    Note over ESP,MCU: Network Initialization Handshake
    ESP->>MCU: down MIIO_net_change local\r
    MCU-->>ESP: model chunmi.cooker.normal2\r\n
    MCU-->>ESP: mcu_version 0026\r\n

    Note over ESP,MCU: Regular Telemetry Polling (every 2-5 sec)
    ESP->>MCU: down get_prop "all"\r
    MCU-->>ESP: {"result":["waiting","0001","null","22","60","-1","60","0607","050415","0003001a","0103","ffff1100..."]}\r\n

    Note over ESP,MCU: User Interaction / Appliance Event (Asynchronous)
    MCU-->>ESP: props button_pressed "start"\r\n
    MCU-->>ESP: props runstatus "running_0001003c"\r\n

    Note over ESP,MCU: Command Execution from IoT
    ESP->>MCU: down set_func "end02"\r
    MCU-->>ESP: result "0"\r\n
```

---

## 3. Downlink Command Reference (ESP $\rightarrow$ MCU)

All downlink commands are ASCII strings prefixed with `down ` and terminated by `\r`.

| Command String | Parameters | Description |
| :--- | :--- | :--- |
| `down get_prop "all"\r` | None | Queries the complete appliance status and sensor array. |
| `down MIIO_net_change local\r` | None | Notifies the MCU that Wi-Fi and local network connectivity are active. |
| `down MIIO_net_change offline\r` | None | Informs MCU that network connectivity was lost (causes Wi-Fi LED to blink or change color). |
| `down set_start "<profile>"\r` | `<profile>` (228 or 242 hex chars) | Initiates cooking using the specified cooking profile. |
| `down set_menu "<profile>"\r` | `<profile>` (228 or 242 hex chars) | Selects a recipe profile on the cooker without immediately activating the heater. |
| `down set_func "end02"\r` | None | Cancels active cooking/warming/timer. Plain `"end"` also cancels; `"endXX"` stores hex cancel code `XX` into `0x100001b6`. |
| `down set_func "nowarn"\r` | None | Suppresses recurring warning chimes (`0x10000330 = 1`). Note: `set_func "ack"` does **not** exist in the LPC11xx MCU firmware. |
| `down set_cancel\r` | None | Direct alias for cancelling (same handler path as `set_func "end"`). |
| `down set_interaction "<flags>,<led>,<lid>,<alarm>"\r` | Comma-separated hex inside one quoted string | Configures LED timeout (`0x10000373`), lid open warning limit (`0x1000038e`), alarm delay (`0x1000038f`), and flags byte (bit 0 `0x01` = LED timeout enable, bit 1 `0x02` = lid warning enable, bit 2 `0x04` = alarm/beeper enable). |
| `down get_temp_history\r` | None | Requests temperature log recorded during eligible active cooking cycles (returns `result "0"` on some profiles such as `Cooking / Steam` `0103`). |
| `down set_cookmenu <slot_hex>\r` | Hex slot (`1`, `2`, `3`, ...) | Selects a built-in preset slot when idle without sending a 242-char profile. |
| `down set_cookstart\r` | None | Starts the currently selected menu when idle without resending a 242-char profile. |
| `down set_setting "<b0>,<b1>[,...]"\r` | Quoted hex params | Updates `0x10000190[0x3a..0x3b]` (and 5 clock/time bytes `0x10000395..0x10000391` when `b1 == 1`) and persists to flash `0xeb000`. |
| `down get_setting\r` | None | Returns `result "%02x%02x"\r\n` (`0x100001ca..0x100001cb`). Byte 0 (`0..1`) omits the recipe ID from `event riceready` when nonzero; byte 1 (`0..2`) controls clock/timer sync behavior (`1` skips `0x99ca` reset and accepts 5 clock bytes in `set_setting`). |
| `down get_cook_data\r` | None | Returns `result "<92 hex chars>"\r\n` (46 bytes from `0x10001a5f`): per-stage cooking execution log (3 header bytes, 10 × 4-byte stage slots written at `0xa30a`, 3 tail bytes captured at stage 5). |
| `down set_factory_reset\r` | None | Resets MCU state/settings. |
| `down MIIO_net_change cloud\r` / `uap\r` / `updating\r` / `unprov\r` | None | Additional supported Wi-Fi state LED announcements. |
| `down MIIO_model_req\r` | None | Requests `model chunmi.cooker.normal2\r\n`. |
| `down MIIO_mcu_version_req\r` | None | Requests `mcu_version 0026\r\n`. |
| `down update_fw\r` | None | Replies `result "busy"\r` if running, else `result "ready"\r` and enters MCU firmware update mode. |

---

## 4. Uplink Status Array Specification

In response to `down get_prop "all"\r`, the MCU returns a single-line JSON string:

```json
{"result":["waiting","0001","null","22","60","-1","60","0607","050415","0003001a","0103","ffff1100ffff011effff001e00001618"]}
```

The array contains exactly **12 elements**:

| Index | Field Name | Example Value | Format / Data Type | Semantic Meaning |
| :---: | :--- | :--- | :--- | :--- |
| **0** | `func` (Mode) | `"waiting"` | ASCII Enum | Primary operational state emitted by `0x49d2..0x4a9e`: `waiting`, `running`, `precook`, `autokeepwarm`, `set01`, `set02`, `set03`. (Note: `"pause"` and `"error"` are **never** emitted here; errors surface via `result[2]` decimal codes and `event *` lines.) |
| **1** | `menu` | `"0001"` | 4 Hex characters | Selected recipe ID (`0001` = Standard Rice / Jingzhu, `0002` = Quick Rice / Kuaizhu, `0003` = Porridge / Zhuzhou, `0004` = Keep Warm, `0100` = Cake, `0101` = Yoghurt, `0103` = Cooking/Steam, etc.). |
| **2** | `stage` | `"null"` / `"02000000ff"` | String | Idle/setup: `"null"`, `"precook"`, `"cooktime"`, `"clocktime"`, or `"11%02x%02x%02x%02x"`. Running: 10-char hex (`Byte 0` = stage ID `0x100003a8`, `Bytes 1..3` = `0x100001b3..0x100001b5`, `Byte 4` = `0x10000334`), or `"10..."` when finished. Fault (`0x1000036c != 0`): decimal error code (`0x100003e3`). |
| **3** | `temp` | `"22"` / `"0b1b1604"` | String / Encoded | **Idle / Precook**: Bottom pan NTC thermistor temperature in °C as decimal string (`0x100003c8`). **Running**: 8-char hex (`0x1000048d, 0x48e, 0x48b, 0x48c`). **Finished / `autokeepwarm`**: 12-char hex (adds `0x1000039a, 0x399`). Use `result[11]` bytes 14–15 for live temperature in all modes. |
| **4** | `t_func` | `"60"` | Decimal String | Remaining duration of current phase in minutes (countdown timer). |
| **5** | `t_precook` | `"-1"` / `"750"` | Signed Decimal String | Scheduled appointment delay in minutes. `"-1"` indicates no delayed timer is set. |
| **6** | `t_cook` | `"60"` | Decimal String | Total duration of the selected cooking program in minutes. |
| **7** | `setting` | `"060f"` | 4 Hex characters | 16-bit configuration bitmask (`"%02x%02x"`). High byte: `0x01`=`0x10000190[8]`, `0x02`=LED timeout enable (`0x10000371`), `0x04`=Auto keep-warm (`0x10000190[7]`), `0x08`=Lid open warning enable (`0x10000384`), `0x10`=Alarm/beeper enable (`0x10000385`), `0x20`=`0x1000032b`. Low byte: `0x10000483`. |
| **8** | `delay` | `"050415"` | 6 Hex characters | Interaction timeouts (hex): Byte 0 = LED off timeout (`0x10000373`, sec), Byte 1 = Lid open limit (`0x1000038e`, sec), Byte 2 = Lid alarm delay (`0x1000038f`, sec). |
| **9** | `version` | `"0003001a"` | 8 Hex characters | Hardcoded in formatter (`0x4ee0..0x4ee6`): Hardware version `0x0003` (`v3`) and MCU firmware version `0x001a` (`v26`). |
| **10**| `favorite` | `"0103"` | 4 Hex characters | Stored favorite profile ID (`0x10000190 + 0x32`). |
| **11**| `custom` | `"ffff11...03051416"` | 32 Hex characters (16 bytes) | Bytes `0..11`: preset appointments/durations (`0x10001b55[0..11]`). Byte `12`: `0x10000346` (stage/mode mirror). Byte `13`: `0x10000347` (phase/state `0..5`). **Byte `14`: live bottom pan NTC °C (`0x100003c8`)**. **Byte `15`: live top lid NTC °C (`0x100003ca`)**. Both temperatures update in **all** modes. |

### 4.1 Cooking Stages (Stage Field Byte 0)

| Stage ID | Stage Name | Description |
| :---: | :--- | :--- |
| `0x00` | Rapid Preheat | Temperature ramp-up to hydrate rice grains gradually. |
| `0x01` | Water Absorbing | Controlled medium heat to optimize grain saturation. |
| `0x02` | Boiling | High-power heating cycle to reach a rolling boil. |
| `0x03` | Gelatinizing | High-temperature steam holding phase to develop sweetness. |
| `0x04` | Braising | Water absorption phase at steady moderate temperature. |
| `0x07` | High-Temp Boil | Full-power burst heating. |
| `0x08` | Flavor Development | Cyclic temperature oscillation for optimal texture. |
| `0x10` | Finished | Program completed; transitions automatically to keep-warm. |

### 4.2 Temperature History Stream (`down get_temp_history`)

When the appliance is running an eligible profile, `down get_temp_history\r` can return historical bottom-pan NTC samples. **However**, `result[11]` bytes 14 and 15 already expose live bottom and top lid NTC temperatures on every `get_prop "all"` poll in all modes, so periodic `get_temp_history` polling is no longer required. 

- **Idle / Unsupported Profile Response**: When `!(running && !precook && !keepwarm)` or when `0x1000019b == 0 && 0x10000361 == 0 && 0x10000362 == 0` (observed on `Cooking / Steam` `0103`), the MCU replies with `result "0"` (`\r\n` on the first guard, `\r` only on the second). Prefer `result[11]` bytes 14–15 for unconditional live temperature telemetry.
- **Active Cooking Response**: The MCU returns an open-ended hex byte stream without a closing quote:
  ```text
  result "161515161c242a3031302f2eaa2f2f2e2f...\r\n
  ```
- **Data Structure**:
  - Each byte (2 hex characters) represents a bottom pan NTC temperature sample in °C (e.g., `0x16` = 22°C, `0x3c` = 60°C, `0x64` = 100°C), recorded approximately every 10–15 seconds.
  - **Stage Delimiter `0xAA`**: The byte `0xAA` (170) is emitted by the MCU firmware whenever the cooking cycle advances to a new cooking stage. Parsers must skip `0xAA` when inspecting recent samples.
  - **Payload Length**: As cooking progresses over 60–90 minutes, the response stream grows up to 500+ characters (~250 bytes). UART receive buffers and software line buffers must be sized to at least 1024 bytes to prevent frame truncation and buffer overflow.


---

## 5. Asynchronous Events & Notifications (MCU $\rightarrow$ ESP)

The host MCU pushes spontaneous events on the serial line without waiting for a poll command.

### 5.1 Appliance Status Updates
- `props button_pressed "<button>"\r\n`: A physical button on the lid was pressed (e.g., `start`, `cancel`, `select`, `timer`).
- `props runstatus "<status>_<payload>"\r\n`: State transition broadcast. Payload structure: `<prefix>_<recipe_8hex><remaining_min_4hex><stage_progress_4hex><code_2hex><param_2hex><param_2hex>`.
  - `notice_<payload>`: Active cooking alert. Notice code byte indicates the alert type:
    - `0x01`: Add Ingredient Notice (recipe step alert)
    - `0x02`: Stir Notice
    - `0x03`: Lid Opened Alert (emitted when lid is opened during cooking)
    - `0x04`: Close Lid Reminder (warning buzzer if lid remains open)
    - `0x06`: Steam Valve Notice
    - `0x07`: Pressure Notice
  - `fire_<payload>`: Heating element active or resumed.
  - `start_<payload>` / `startp_<payload>`: Cooking program initiated.
  - `cancel_<payload>`: Cooking program cancelled.
  - `pause_<payload>`: Cooking program paused.
  - `resume_<payload>` / `resumep_<payload>`: Cooking program resumed.
  - `finish_<payload>` / `finisha_<payload>`: Cooking program finished.
- `props work_status "<status>"\r\n`: Cooker operating phase update (`standby`, `preorder`, `cooking-selected`, `cooking-delicacy`, `cooking-quickly`, `cooking-porridge`, `keepwarm`, `idle`, `busy`).
- `props ota_state "%s"\r\n`: OTA state notification during MCU firmware updates.
- `event riceready "%04x","keepwarm"\r\n` or `"standby"\r\n`: Emitted when cooking program completes and ready chime plays.
- Additional `props runstatus` prefixes in MCU binary (`0x4754..0x47f0`): `menuf`, `menu`, `error`, `version`.

### 5.2 Sensor & Safety Alarms
The LPC11xx MCU executes continuous hardware safety diagnostics and broadcasts alarms if faults occur:

| Event String | Description | Action Required |
| :--- | :--- | :--- |
| `event nopan\r\n` | The inner cooking pot was lifted or removed during cooking. | Heater pauses immediately until pot is replaced. |
| `event bottomsensorbad\r\n` | Bottom center pan NTC thermistor is open-circuit or shorted. | Inverter locked out; fatal hardware error. |
| `event topsensorbad\r\n` | Lid temperature NTC thermistor is disconnected or faulty. | Inverter locked out; fatal hardware error. |
| `event igbtsensorbad\r\n` | Power transistor (IGBT) heatsink thermistor faulty. | Inverter locked out. |
| `event botsensorhigh\r\n` | Pot bottom over-temperature protection tripped. | Emergency heater shutdown (dry boil protection). |
| `event topsensorhigh\r\n` | Lid over-temperature protection tripped. | Heater power reduced or stopped. |
| `event igbtsensorhigh\r\n` | Resonant inverter IGBT heatsink over-temperature. | Fan boosted, induction drive throttled. |
| `event hvprotection\r\n` | AC mains over-voltage detected. | Safety shutdown. |
| `event lvprotection\r\n` | AC mains under-voltage / brownout detected. | Safety shutdown. |
| `event wirebroken\r\n` | Induction coil harness or thermistor wiring broken. | Immediate lockout. |

### 5.3 System & Hardware Lifecycle Events
- `reboot\r\n`: Emitted by host MCU upon logic reset or power-on.
- `restore\r\n`: Emitted when the physical Wi-Fi reset button (`KEY` pin) is held. Causes the ESP to switch to Fallback AP / Captive Portal mode and send `down MIIO_net_change unprov\r` (orange pulsing LED).
- `factory\r\n`: Emitted during factory self-test entry.

---

## 6. Command Execution Return Codes

When receiving configuration or command frames (`set_start`, `set_func`, `set_interaction`), the MCU responds with simple status strings:

| Response String | Meaning |
| :--- | :--- |
| `result "0"\r\n` | Command accepted and executed successfully. |
| `result "ready"\r\n` | Subsystem ready for next operation. |
| `result "busy"\r\n` | Subsystem currently executing another operation; retry later. |
| `ok\r\n` | Acknowledged. |
| `error\r\n` | Invalid command syntax, forbidden state, or parameter out of bounds. |

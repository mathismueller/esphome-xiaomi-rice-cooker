# 2026-12-28: LPC11xx MCU Disassembly Verification & Live Cooking Audit

## Context
During a live test cook (`Cooking / Steam`, profile `0103`, water in pot, lid closed then opened) on ESPHome `2026.12.2` with `VERBOSE` UART logging enabled, the Home Assistant temperature sensor stayed flat at `18 °C` while heating from `20 °C` to `60 °C`, even though `down get_temp_history` was polled every 12 seconds.

Using Capstone Thumb-1 disassembly of the embedded NXP LPC11xx MCU binary in `dumps/stock_esp8285_full_flash_2mb.bin` (`0x182000..0x18ff60`, length `0xdf60`, ~57 KB; `ADR` references match offset `0` directly), we verified:
1. Why live cooking temperature failed on `Cooking / Steam` and where **both** live NTC temperatures are unconditionally reported.
2. Every element of the 12-field `get_prop "all"` status array.
3. Every command currently used by `chunmi_cooker` (catching two real bugs!) and every unused/undocumented command in the MCU dispatcher.
4. Asynchronous uplink events (`props`, `event`, `mcu_version`, `model`).

---

## 1. Live Test Cook Evidence (`Cooking / Steam` / `0103`)

Captured live over ESPHome API `VERBOSE` logging at `192.168.188.230`:

- **Idle before cook (`20:33:51`)**:
  `result "waiting","0001","null","20","60","-1","60","060f","050415","0003001a","0105","ffff1100ffff011effff00320a001416"`
- **Running, lid closed (`20:35:18` → `20:36:27`)**:
  - `20:35:18`: `result "running","0103","03010000ff","0b1b1604","30","-1","30","0207","050415","0003001a","0105","ffff1100ffff011effff001e03051416"` (`0x14` = 20 °C, `0x16` = 22 °C)
  - `20:35:36`: `...03051e16` (`0x1e` = 30 °C, `0x16` = 22 °C)
  - `20:35:57`: `...03052817` (`0x28` = 40 °C, `0x17` = 23 °C)
  - `20:36:27`: `...03053017` (`0x30` = 48 °C, `0x17` = 23 °C)
  - Every `down get_temp_history` poll returned `result "0"` (even >60 s into heating).
- **Running, lid open (`20:37:27` → `20:37:45`)**:
  - `20:37:27`: `...03053917` (`0x39` = 57 °C, `0x17` = 23 °C)
  - `20:37:45`: `...03053c17` (`0x3c` = 60 °C, `0x17` = 23 °C)
  - `down get_temp_history` continued returning `result "0"`.
- **Immediately after cancel (`20:37:54` → `20:37:57`)**:
  - `20:37:54`: `result "waiting","0105","null","59","50","-1","50","060f","050415","0003001a","0105","ffff1100ffff011effff003200003b17"` (`result[3]="59"`, `0x3b` = **59**)
  - `20:37:57`: `result "waiting","0105","null","57","50","-1","50","060f","050415","0003001a","0105","ffff1100ffff011effff003200003917"` (`result[3]="57"`, `0x39` = **57**)

---

## 2. Verified `get_prop "all"` Formatter (`0x49ac..0x4f48`)

Each field verified directly from Thumb-1 instructions:

| Index | Field | Exact MCU Formatting & Source | Misconception / Bug Found |
| :---: | :--- | :--- | :--- |
| **0** | `func` | Emits `"running"`, `"waiting"`, `"precook"`, `"autokeepwarm"`, `"set01"`, `"set02"`, or `"set03"` (`0x49d2..0x4a9e`). | Old docs listed `"pause"` and `"error"`. Neither string is emitted here (`"error"` and `"pause"` do not exist in the binary). `chunmi_cooker.cpp` checking `mode == "error"` can never trigger from `get_prop`. |
| **1** | `menu` | `*(uint16_t*)(0x10000190 + 0x30)` formatted as 4 hex chars (`0x4aa8`), or `*(uint16_t*)0x100003f8` when `autokeepwarm` (`0x4ae0`). | Matches docs. After cancelling `0103`, MCU reverted to `0105` (stored favorite/preset slot). |
| **2** | `stage` | If `0x1000036c != 0`: `"%d", *(uint8_t*)0x100003e3` (error code!). Else if running (`0x10000190[0x10]==1`): `"10%02x%02x%02x%02x"` if `0x10000359==1`, else `"%02x%02x%02x%02x%02x"` (`0x100003a8`, `0x100001b3..0x100001b5`, `0x10000334`). Else: `"precook"` (`0x10000368`), `"cooktime"` (`0x1000036a`), `"clocktime"` (`0x10000367`), `"11%02x%02x%02x%02x"` (`0x10000359==1`), or `"null"`. | Old docs omitted `"cooktime"`, `"clocktime"`, `"precook"`, `"11..."`, and decimal error codes. `chunmi_cooker.cpp` also decodes `03` as `"Gelatinization"` immediately on `Cooking / Steam` (`03010000ff`). |
| **3** | `temp` | If `0x10000359==1` or `autokeepwarm` (`0x10000190[0x14]==1`): **12-char hex** (`0x1000048d, 0x1000048e, 0x1000048b, 0x1000048c, 0x1000039a, 0x10000399`). Else if running and not precook (`[0x10]==1 && [0x13]==0`): **8-char hex** (`0x1000048d, 0x1000048e, 0x1000048b, 0x1000048c`). Else: decimal `"%d", *(uint8_t*)0x100003c8`. | Old docs said running always emits 12-char hex; live run confirmed 8-char hex (`"0b1b1604"`). |
| **4..6** | `t_func`, `t_precook`, `t_cook` | Remaining, scheduled delay (`-1` if inactive), and duration in minutes (`0x4be4..0x4ce6`). | Matches docs. |
| **7** | `setting` | `"%02x%02x"`: high byte bits `0x01`=`0x10000190[8]`, `0x02`=`0x10000371` (LED timeout enable), `0x04`=`0x10000190[7]` (Auto Keep Warm), `0x08`=`0x10000384` (Lid open warning enable), `0x10`=`0x10000385` (alarm/beeper enable), `0x20`=`0x1000032b`. Low byte = `*(uint8_t*)0x10000483`. | Old docs only documented bits `0x04` and `0x08`. |
| **8** | `delay` | `"%02x%02x%02x"`: `0x10000373` (LED timeout sec), `0x1000038e` (lid warning sec), `0x1000038f` (alarm delay sec). | Matches docs. |
| **9** | `version` | Hardcoded `movs r2, #3; movs r3, #0x1a` → `"0003001a"` (`0x4ee0..0x4ee6`). | Matches observed `v3` / `v26`. |
| **10** | `favorite` | `*(uint16_t*)(0x10000190 + 0x32)` (`0x4ef0`). | Matches docs. |
| **11** | `custom` | **32 hex chars (16 bytes)** (`0x4efa..0x4f48`): bytes `0..11` = `0x10001b55[0..11]`, byte `12` = `0x10000346`, byte `13` = `0x10000347`, **byte `14` = `0x100003c8` (bottom pan NTC °C)**, **byte `15` = `0x100003ca` (top lid NTC °C)**. | **Major discovery:** Docs previously labeled all 32 chars as preset appointments. Bytes 14 & 15 expose live bottom and top lid NTC temperatures in **all** modes every poll. |

### NTC Sensor Verification
- **`0x100003c8` (bottom pan NTC °C)**:
  - Identical address used for `result[3]` when idle (`0x4bd6`) and `result[11]` byte 14 always (`0x4f1a`).
  - Overheat protection at `0x087e..0x0896` checks `0xaa..0xc3` (**170–195 °C**).
- **`0x100003ca` (top lid NTC °C)**:
  - Output in `result[11]` byte 15 always (`0x4f16`).
  - Overheat protection at `0x0966..0x097e` checks `0x82..0xc3` (**130–195 °C**).
  - Lid-open / high-temp check at `0x269c` compares `>= 0x50` (**80 °C**) alongside `0x1000038e` / `0x1000038f`.
  - Also used in `0x1a74` (`0x46..0x61` / 70–97 °C hysteresis and `>= 0x62` / 98 °C latch).
- **`0x100003cb`** is referenced adjacent to `0x3ca` at `0x7cda` (likely IGBT heatsink NTC; not emitted in `get_prop`).
- **`0x10000346`** (byte 12) is written alongside stage byte `0x100003a8` at `0x2342..0x2348` (observed: `0x0a` waiting before cook, `0x03` running, `0x00` after cancel).
- **`0x10000347`** (byte 13) is a state/phase indicator updated in `0xb8fc..0xb9ce` (values `0..5`; observed: `0x00` waiting, `0x05` running).

---

## 3. Why `down get_temp_history` Returned `result "0"` (`0x45ea..0x46b4`)

Note: Earlier notes listed `0x4610` as the entry point; actual entry is **`0x45ea`**. The handler checks:
1. `0x10000190[0x10] == 1` (running)
2. `0x10000190[0x13] == 0` (not precook)
3. `0x10000190[0x12] == 0` (not keepwarm)
   - If any fails → `result "0"\r\n` (`0x45fe`).
4. `0x10000190[0x0b] == 1` **OR** `0x10000361 != 0` **OR** `0x10000362 != 0`
   - If all three are `0` → `result "0"\r\n` (`0x46a4`, note `\r` without `\n`!).
5. Only when passed does it dump `0x100003fc` bytes starting at `0x10000190 + 0x42` (`0x100001d2`), emitting `result "` with **no closing quote** when length > 0 (`0x4630..0x4696`), or `result ""` when length == 0 (`0x4640`).

Because `Cooking / Steam` (`0103`) returned `result "0"` on every poll (both closed and open lid) while `result[11]` bytes 14 & 15 updated accurately every 3 seconds, **`chunmi_cooker` should read live bottom (and optionally top lid) temperature directly from `result[11]`** instead of relying on `get_temp_history`.

---

## 4. Command Dispatcher Audit (`0x4fec..0x5d14`)

Complete list of all 21 commands recognized by the MCU (in exact dispatch order):

### 4.1 Currently Used Commands — Status & Bugs

| Command | Address | Status | Findings |
| :--- | :--- | :--- | :--- |
| `set_func "end02"` | `0x517a..0x51fc` | **OK** | Matches `"end"`, parses 2-char hex reason (`02`) into `0x100001b6`, checks closing quote, sets `[0x10000190]=2` and (if running) `[0x100001b7]=1`. Plain `"end"` also works (`0x51de`). |
| `set_func "nowarn"` | `0x516c..0x519a` | **OK** | Sets `[0x10000190]=0x14` and `[0x10000330]=1` (suppresses warning check at `0x2678`). |
| `set_func "ack"` | — | **BUG (Non-existent)** | String `"ack"` does **not** exist anywhere in the MCU firmware. `set_func` silently ignores it. |
| `get_prop "all"` | `0x520c..0x524e` | **OK (Parser needs updates)** | Sets `0x100003e2=1` and updates `0x10000492` from `0x100003a2` when running, then calls `0x49ac`. |
| `set_interaction` | `0x526a..0x528c`, `0x54e8..0x5588` | **BUG (Wrong format)** | MCU expects **4 comma-separated hex values inside one quoted string**: `down set_interaction "<flags>,<led_hex>,<lid_hex>,<alarm_hex>"\r` (parsed with `%[^,]` and `%[^"]`). `chunmi_cooker.cpp` currently sends `"0607" "5" "4" "15"` (separate quoted space-separated arguments), so it cannot parse properly! Flags byte bits: `0x01`→`0x10000371`, `0x02`→`0x10000384`, `0x04`→`0x10000385`. |
| `set_menu` | `0x5620` | **OK** | Sets `0x10000323=1`, clears `0x10000190[6]`, rejects when running/busy (`0x10000190[0x10] | 0x10000318 | 0x1000036c`). |
| `set_start` | `0x57d8` | **OK** | Sets `0x10000323=1`, clears `0x10000190[6]`, parses and starts 242-hex profile. |
| `get_temp_history` | `0x59f8` → `0x45ea` | **OK (Unreliable across profiles)** | Sets `[0x10000190]=8`. Returns `"0"` for `Cooking / Steam`; superseded by `result[11]` bytes 14 & 15. |
| `MIIO_net_change local` | `0x5c56..0x5c90` | **OK** | Sets `[0x10000190+3]=1`, `[0x10000190+0xe]=1`, `[0x10000190+9]=0`, `[0x100001b0]=1`; persists to flash `0xef000` if `0x10000318==0`. |
| `MIIO_net_change offline` | `0x5c92..0x5cb2` | **OK** | Sets `[0x100001b0]=5`; persists to flash `0xef000`. |
| `MIIO_net_change updating` | `0x5b4a..0x5b9a` | **OK** | Clears `0x10000178`, sets `0x100003cd=1`, `[0x10000190]=4`, persists to flash `0xef000`. |
| `MIIO_net_change unprov` | `0x5c08..0x5c54` | **OK** | Clears `0x100003cd` (plays chime if previously updating), sets `[0x10000190+2]=1`, `[0x100001b0]=1`, persists to flash `0xef000`. |

### 4.2 Unused / Previously Undocumented Commands

| Command | Address | Behavior |
| :--- | :--- | :--- |
| `set_cancel` | `0x51fe..0x520a` | Identical cancel path to `set_func "end"` (`[0x10000190]=2`, `[0x100001b7]=1` if running). |
| `set_factory_reset` | `0x5250..0x5268` | Resets state/buzzer (`bl #0xc728`, `bl #0xc6a6`), sets `0x10000369=1`, `[0x10000190]=0x16`. |
| `set_cookmenu <slot_hex>` | `0x558e..0x561e` | Selects built-in preset slot (`1`, `2`, `3`, etc.) when idle without uploading a 242-char profile. |
| `set_cookstart` | `0x57b2..0x57d6` | Starts the currently selected menu (`[0x10000190+0xf]=1`) when idle without resending a 242-char profile. |
| `set_setting` | `0x5a14..0x5b1a` | Parses quoted hex params, stores `0x10000190[0x3a..0x3b]` (if byte 1 == `1`, also parses 5 clock/time bytes `0x10000395..0x10000391`), persists to flash `0xeb000`. |
| `get_setting` | `0x5b1c..0x5b2c` → `0x45d2` | Sets `[0x10000190]=0x17`; replies `result "%02x%02x"\r\n` (`0x100001ca..0x100001cb`). Byte 0 (`0..1`) suppresses `"%04x",` in `event riceready` (`0x4054`/`0x4076`); byte 1 (`0..2`) controls clock-sync reset (`1` skips `0x99ca` at `0x5fe2`). |
| `get_cook_data` | `0x5b2e..0x5b48` → `0x46b6` | Sets `[0x10000190]=0x13`; replies `result "<92 hex chars>"\r\n` (46 bytes from `0x10001a5f`): per-stage cooking summary (3 header bytes, 10 × 4-byte stage slots written at `0xa30a`, 3 tail bytes captured at stage 5). |
| `update_fw` | `0x5b9c..0x5bd8` → `0x46fa` | Sets `[0x10000190]=9`; replies `result "busy"\r` if running, else sets `[0x10000190+0x18]=1` and replies `result "ready"\r`. |
| `MIIO_net_change uap` | `0x5bda..0x5c06` | Sets `[0x100001b0]=3`; persists to flash `0xef000`. |
| `MIIO_net_change cloud` | `0x5cb4..0x5cdc` | Sets `[0x100001b0]=2`; persists to flash `0xef000` if `0x10000318==0`. |
| `MIIO_model_req` | `0x5cde..0x5cf8` | Sets `[0x10000190]=0x12` → emits `model chunmi.cooker.normal2\r\n`. |
| `MIIO_mcu_version_req` | `0x5cfa..0x5d12` | Sets `[0x10000190]=0x11` → emits `mcu_version 0026\r\n`. |

---

## 5. Additional Uplink Strings Verified

- `props ota_state "%s"` (`0x3c9c`)
- `props work_status "%s"` (`0x3cb4`) — known values (`0x4800..0x4878`): `standby`, `preorder`, `cooking-selected`, `cooking-delicacy`, `cooking-quickly`, `cooking-porridge`, `keepwarm`, `idle`, `busy`.
- `props runstatus "%s_%04x%04x"` / `"%s_..."` (`0x3cd8`, `0x47cc`) — known prefixes (`0x4754..0x47f0`): `startp`, `start`, `menuf`, `menu`, `cancel`, `finisha`, `finish`, `cooking`, `notice`, `error`, `resumep`, `resume`, `version`, `fire`.
- `event riceready "%04x","keepwarm"\r\n` or `"standby"\r\n` (`0x4308..0x4330`).
- All 10 fault/interlock events (`0x41f0..0x42e8`): `bottomsensorbad`, `nopan`, `topsensorbad`, `igbtsensorbad`, `hvprotection`, `lvprotection`, `wirebroken`, `igbtsensorhigh`, `botsensorhigh`, `topsensorhigh`.

---

## 6. Recommended Firmware Fixes (Not Applied Yet)

1. **Read live bottom pan temperature from `result[11]` byte 14** (hex chars `[28..29]` when `strlen(custom_str) == 32`) in `parse_json_result_()`, working in every mode including `Cooking / Steam`. Optionally expose **top lid temperature** from byte 15 (`[30..31]`) as a new sensor. Remove or demote the `get_temp_history` poll.
2. **Fix `set_interaction()` format** to `down set_interaction "%x,%x,%x,%x"\r` (comma-separated flags/LED/lid/alarm inside one quoted string) instead of space-separated quoted strings.
3. **Remove or repurpose `acknowledge()` / `down set_func "ack"`** (command does not exist in MCU firmware).
4. **Fix error/mode detection in `parse_json_result_()`**: handle `set01`/`set02`/`set03` modes, and detect MCU errors from numeric `result[2]` (when `0x1000036c != 0`) as well as `event *` lines — stop relying on `mode == "error"`. Also handle `cooktime`, `clocktime`, `precook`, and `11...` in `result[2]`.
5. **Revisit `decode_stage_name()`** for non-rice profiles (`Cooking / Steam` reports byte 0 = `0x03` immediately).
6. **Optional enhancements**: use `MIIO_model_req` / `MIIO_mcu_version_req` on boot, `set_cookmenu`/`set_cookstart` for stock slots, or `get_cook_data` / `get_setting` diagnostics.

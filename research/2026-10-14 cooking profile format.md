# Reverse Engineering: Chunmi IH Rice Cooker Profile Format & Stage Curves

This document details the binary format of the cooking profile strings, the **NXP LPC11xx MCU firmware acceptance rules** (reverse-engineered from the microcontroller binary disassembly), and the **decoded stage curves for all default profiles** on the **Xiaomi IH Rice Cooker** (`IHFB01CM` / `chunmi.cooker.normal2`).

Profiles are transmitted from the ESP8285 Wi-Fi module to the host NXP LPC11xx MCU via UART using:
* `down set_start "<profile>"\r` (Initiates cooking cycle immediately)
* `down set_menu "<profile>"\r` (Selects profile on the lid display without engaging the heater)

---

## 1. MCU Firmware Profile Acceptance Rules

Disassembly of the MCU firmware command handlers (`set_menu` at `0x5642` and `set_start` at `0x57fa`) reveals the strict validation logic executed by the appliance microcontroller:

```mermaid
flowchart TD
    RX["Receive Command: set_start / set_menu"] --> LEN{"Hex Length == 242 chars?<br>(121 decoded bytes)"}
    LEN -- No --> ERR7["Reject: Error Code 7<br>(Invalid Length)"]
    LEN -- Yes --> CRC{"CRC-16/CCITT Valid?<br>(bl 0x4fc0)"}
    CRC -- No --> ERRC["Reject: Checksum Mismatch<br>(0x58e8)"]
    CRC -- Yes --> ID{"Check Menu ID<br>(Bytes 0x00-0x01)"}
    ID -- "0x0001 (Fine Rice)" --> S1["Execute Built-in Fine Rice Routine"]
    ID -- "0x0002 (Quick Rice)" --> S2["Execute Built-in Quick Rice Routine"]
    ID -- "0x0003 (Porridge)" --> S3["Execute Built-in Porridge Routine"]
    ID -- "0x0004 (Keep Warm)" --> S4["Execute Built-in Keep Warm Routine"]
    ID -- "0x0005 to 0x00FF" --> ERRRES["Reject: Error Code 7<br>(Reserved System IDs)"]
    ID -- "0x0100 to 0xFFFF" --> CUST["ACCEPTED AS CUSTOM / EXTENDED PROFILE"]
    CUST --> PARAMS["Parse User Durations (Bytes 0x03-0x08) & Texture (Bytes 0x09-0x0A)"]
    PARAMS --> EXEC["Load Dynamic Stage Curves & Engage Induction Drive (bl 0x813c / 0x7c32)"]
```

### 1.1 Summary of Accepted Custom Profiles
1. **Length Constraint**: The payload **must be strictly 242 hexadecimal characters** (121 bytes). Profiles of length 228 (used in older pressure cooker models) are rejected with error code 7.
2. **Checksum Constraint**: The final 2 bytes must match the big-endian **CRC-16/CCITT (poly `0x1021`, init `0x0000`)** computed across the first 119 bytes (`bl 0x4fc0`).
3. **Menu ID Rules**:
   - `0x0001` - `0x0004`: Hardcoded built-in programs (Standard Rice, Quick Rice, Porridge, Keep Warm).
   - `0x0005` - `0x00FF`: **Reserved by MCU logic**. The MCU performs `cmp r0, #255; bls error`, rejecting any ID in this range.
   - **`0x0100` - `0xFFFF`**: **Accepted as Custom / Extended Profiles!**
     - Stock extensions use `0x0100` (Cake), `0x0103` (Steam / Cooking), and `0x0104` (Sweet Rice).
     - Any third-party, Home Assistant, or app-generated profile must use an ID $\ge \mathbf{0x0100}$.
4. **Duration & Bounds Checks**:
   - For custom profiles, the default duration is read from Bytes `0x03` - `0x04` (`HH:MM`).
   - If Byte `0x02` has bit 1 set, the cooker enables timer adjustment on the lid buttons between Min (`0x07-0x08`) and Max (`0x05-0x06`).
   - If Min and Max are zero, the duration is locked as fixed.
5. **Rice Type & Texture Adaptation**:
   - When Byte `0x02` bit 6 (`0x40`) or bit 7 (`0x80`) is set, the MCU extracts:
     - **Texture / Hardness**: Byte `0x09` (bits 0–4: `0` = Soft, `1` = Normal, `2` = Firm).
     - **Rice Variety**: Byte `0x0A` (bits 0–5: variety index corresponding to grain starch ratios).

---

## 2. Profile Memory Layout

```
+--------+--------+--------------------------------------------------------+
| Offset | Length | Section Description                                    |
+--------+--------+--------------------------------------------------------+
| 0x00   | 12 B   | Profile Header & Duration Limits                       |
| 0x0C   | 14 B   | Stage 1: Rapid Preheat                                 |
| 0x1A   | 14 B   | Stage 2: Water Absorption                              |
| 0x28   | 14 B   | Stage 3: Rolling Boil                                  |
| 0x36   | 14 B   | Stage 4: High-Temp Gelatinization (Dynamic Boil-off)   |
| 0x44   | 45 B   | Hold / Control Table (sparse 11 x 9-byte stage matrix) |
| 0x71   | 6 B    | Trailer / Special Flags (copied to 0x10000408..0x40D)  |
| 0x77   | 2 B    | CRC-16/CCITT Checksum (poly 0x1021, init 0x0000)       |
+--------+--------+--------------------------------------------------------+
Total: 121 Bytes (242 Hex Characters)
```

### 2.1 14-Byte Stage Record Structure (Stages 1–4)

Each phase segment (`0x0C`–`0x43`) conforms to this 14-byte descriptor:

| Sub-Offset | Field Name | Type | Description |
| :---: | :--- | :--- | :--- |
| `+0x00 - +0x01` | **Phase Duration** | `uint16_t` (BE) | Timeout in seconds (e.g. `0x00A0` = 160s, `0x012D` = 300s). Value `0xFFFF` indicates dynamic slope hold (countdown pauses until water boil-off is detected by the bottom NTC). |
| `+0x02 - +0x03` | **Target Pan Temp** | `uint16_t` (BE) | Bottom center NTC threshold in °C (e.g. `0x0069` = 105°C, `0x0070` = 112°C). |
| `+0x04` | **Stage Index** | `uint8_t` | Operating stage index (`0x03` = preheat, `0x04` = absorption, `0x05` = boiling, `0x06` = gelatinization). |
| `+0x05` | **Heating Ramp Mode** | `uint8_t` | `0x00`: Constant temperature hold<br>`0x01`: Linear PID temperature ramp |
| `+0x06 - +0x07` | **Lid Heater Target** | `uint16_t` (BE) | Upper lid anti-condensation heater target (`0x0373` = 115°C, `0x0374` = 116°C). |
| `+0x08 - +0x09` | **Intermittent Duty** | `uint16_t` (BE) | Low-power pulsation duty parameter. |
| `+0x0A - +0x0B` | **Stage Delimiter** | `uint16_t` (BE) | Phase boundary delimiter (`0x085A`, `0x095A`, `0x0A5A`, `0x0C5A`). |
| `+0x0C - +0x0D` | **Interlock Flags** | `uint16_t` (BE) | Safety interlock status (`0x0200`, `0x0400`, `0x0401`). |

### 2.2 Decoded 45-Byte Hold / Control Table (`0x44`–`0x70`)

Disassembly of the LPC11xx profile unpacker (`0x724e..0x7328`), stage loader (`0xad8c..0xaf12`), threshold checks (`0xa250..0xa2f4`), and PWM loop (`0xa522..0xa5ac`, 1-second tick at `0x1ac4`/`0x1b7a`) proves that bytes `0x44..0x70` (`0x2d` = 45 bytes) are a **sparse encoding of an 11-row × 9-byte stage matrix** stored in RAM at `0x1000040e..0x10000470`.

Each row `r` (`0..10`) at `0x1000040e + r * 9` is copied by `0xad8c` into the active control struct (`0x10001a8d` and `0x1000039c`):

| Col | RAM Offset (active) | Meaning | Unit / Behavior |
| :---: | :---: | :--- | :--- |
| `0` | `0x100003e8` (`u16`) | **Phase duration** (`dur`) | Minutes (`0x00` = skip immediately, `0xFF` = remaining user duration). Checked by `0xa2f4` against elapsed stage minutes (`0x1000031f`). |
| `1` | `0x100003a9` | **Bottom advance temp** (`b_adv`) | °C. If bottom NTC (`0x100003c8`) `> b_adv` for 3 ticks, `0xa27c` triggers stage advance. |
| `2` | `0x100003aa` | **Lid advance temp** (`l_adv`) | °C. If lid NTC (`0x100003ca`) `> l_adv` for 3 ticks, `0xa250` triggers stage advance. |
| `3` | `0x100003ab` | **Bottom target cutoff** (`b_tgt`) | °C. If bottom NTC `> b_tgt` for 3 ticks, `0xa2a8` sets `0x100003c2 = 1` and `0xa522` pauses IH coil output until bottom NTC `<= b_tgt`. **No minimum temp check exists.** |
| `4` | *(not copied)* | **Constant / reserved** | `0x6E` (110) in rows 5–8; never read by `0xad8c`. |
| `5` | `0x100003af` | **IH PWM ON ticks** (`ih_d`) | Seconds ON per `ih_p`-second period (`0xa582..0xa590`). |
| `6` | `0x100003ac` | **Lid target cutoff** (`l_tgt`) | °C. If lid NTC `> l_tgt` for 3 ticks, `0xa2ce` sets `0x100003c1 = 1` and `0xa546` pauses lid heater until lid NTC `<= l_tgt`. |
| `7` | `0x100003b1` | **Lid PWM ON ticks** (`lid_d`) | Seconds ON per **hardcoded 32-second** (`0x20`) period (`0xa592..0xa5ac`). |
| `8` | `0x100003ae` | **IH PWM period** (`ih_p`) | Seconds (`uint8_t`, 1–255; stock profiles use `0x10` = 16 s). |

> [!NOTE]
> `0x7256..0x7314` performs 48 byte stores from the 45 unique bytes `0x44..0x70`: profile byte **`0x5d`** (`lid_d`) is replicated into **rows 6, 7, 8, and 10 col 7**. Bytes not listed below retain their previous/initialized value in RAM.

#### Exact Profile Byte → `(Row, Col)` Map (`0x44`–`0x70`)

| Profile Offset | Target `(Row, Col)` | Field | `yoghurt` (`0101`) | `cooking` (`0103`) | `cake` (`0100`) |
| :---: | :---: | :--- | :---: | :---: | :---: |
| `0x44`–`0x46` | `(1,0), (1,3), (1,5)` | `dur, b_tgt, ih_d` | `0, 40, 10` | `0, 40, 10` | `0, 40, 10` |
| `0x47`–`0x49` | `(2,0), (2,3), (2,5)` | `dur, b_tgt, ih_d` | `15, 39, 3` | `0, 60, 0` | `0, 60, 0` |
| `0x4a`–`0x4e` | `(3,0), (3,1), (3,2), (3,3), (3,5)` | `dur, b_adv, l_adv, b_tgt, ih_d` | `0, 145, 85, 115, 0` | `30, 145, 85, 115, 14` | `8, 145, 120, 50, 6` |
| `0x4f`–`0x50` | `(4,0), (4,5)` | `dur, ih_d` | `0, 0` | `0, 0` | `0, 0` |
| `0x51`–`0x57` | `(5,0..5), (5,8)` | `dur, b_adv, l_adv, b_tgt, c4, ih_d, ih_p` | `0, 130, 120, 115, 110, 0, 16` | `0, 130, 120, 115, 110, 0, 16` | `30, 130, 120, 102, 110, 4, 16` |
| `0x58`–`0x5d` | `(6,0), (6,3..7)` | `dur, b_tgt, c4, ih_d, l_tgt, lid_d` | `0, 117, 110, 0, 40, 5` | `0, 117, 110, 0, 105, 10` | `0, 130, 110, 0, 105, 15` |
| `0x5e`–`0x64` | `(7,0), (7,1), (7,3..6), (7,8)` | `dur, b_adv, b_tgt, c4, ih_d, l_tgt, ih_p` | `0, 117, 130, 110, 0, 40, 16` | `0, 117, 130, 110, 0, 105, 16` | `255, 150, 102, 110, 4, 105, 16` |
| `0x65`–`0x6b` | `(8,0), (8,1), (8,3..6), (8,8)` | `dur, b_adv, b_tgt, c4, ih_d, l_tgt, ih_p` | **`255, 117, 39, 110, 2, 40, 16`** | `255, 117, 110, 110, 8, 105, 16` | `0, 130, 130, 110, 0, 105, 16` |
| `0x6c`–`0x6d` | `(9,0), (9,6)` | `dur, l_tgt` | `0, 105` | `0, 105` | `0, 105` |
| `0x6e`–`0x70` | `(10,0), (10,3), (10,5)` | `dur, b_tgt, ih_d` | `0, 90, 0` | `0, 90, 0` | `0, 90, 0` |

> [!TIP]
> In **byte `0x65..0x6b` (Row 8)**, all non-rice/non-keep-warm modes (`type = flags & 0x1F` other than `1`, `2`, `12` — e.g. `yoghurt` = `9`, `cooking` = `6`, `cake` = `8`) dispatch through `0xac1c`. Setting **`0x65 = 0xFF`**, **`0x66 = 0x75` (117 °C)**, **`0x67 = target_C`**, **`0x69 = ih_duty_sec`**, **`0x6b = ih_period_sec`**, **`0x5c/0x63/0x6a = lid_target_C`**, and **`0x5d = lid_duty_sec`** turns the cooker into a hardware-regulated constant-temperature bath for arbitrary user durations!

The 6-byte trailer `0x71..0x76` is copied verbatim to `0x10000408..0x1000040d` (`0x7320`). All stock profiles leave it all-zero; value `0xAA` at `0x71` triggers a special check at `0xa8ee`.

Also confirmed: **0x1000031d** (IH inverter power/frequency level sent over the internal bus command `0x54`) is clamped to `0x46..0x78` (70–120, default `0x6E` = 110) and is **not** exposed inside the profile payload.

---

## 3. Decoded Stage Curves for Default Profiles

### 3.1 Fine Rice (*Jingzhu*, Menu `0x0001` - 60 Minutes)
Designed for optimal starch gelatinization, sweetness development, and fluffy texture:

```
[00:00] -- Preheat (160s @ 105°C) -> [02:40]
[02:40] -- Water Absorbing (235s @ 107°C) -> [06:35]
[06:35] -- Rolling Boil (300s @ 110°C) -> [11:35]
[11:35] -- Gelatinization (Dynamic Boil-off @ 112°C, ~26m) -> [37:55]
[37:55] -- Braising & Steam Holding (1325s / 22m @ 90°C) -> [60:00]
[60:00] -- Transition to Auto Keep-Warm (73°C)
```

| Phase | Duration | Target Pan Temp | Lid Target | Description |
| :--- | :---: | :---: | :---: | :--- |
| **Stage 1: Rapid Preheat** | 160 sec (2m 40s) | 105°C | 115°C | Initial temperature ramp to begin warming grain core without thermal shock. |
| **Stage 2: Water Absorption** | 235 sec (3m 55s) | 107°C | 116°C | Controlled medium-power hold to maximize water penetration into rice starch. |
| **Stage 3: Rolling Boil** | 300 sec (5m 00s) | 110°C | 116°C | Full inverter induction burst to reach rolling boil and agitate grains evenly. |
| **Stage 4: Gelatinization** | Dynamic (`0xFFFF`) | 112°C | 118°C | Intense steam holding. Countdown halts until water is fully absorbed and bottom NTC rises to 112°C. |
| **Stage 5: Braising & Simmer** | 1325 sec (22m 05s) | 90°C | 110°C | Low-power simmering to settle grains, develop natural sugars, and vent excess steam. |
| **Completion** | — | 73°C | 78°C | Transitions automatically to `autokeepwarm`. |

---

### 3.2 Quick Rice (*Kuaizhu*, Menu `0x0002` - 40 Minutes)
Accelerated cooking curve with shortened preheat and absorption phases:

```
[00:00] -- Rapid Preheat (210s @ 105°C) -> [03:30]
[03:30] -- Fast Absorption (300s @ 107°C) -> [08:30]
[08:30] -- Rolling Boil (386s @ 110°C) -> [14:56]
[14:56] -- Gelatinization (Dynamic Boil-off @ 112°C, ~24m) -> [39:20]
[39:20] -- High-Speed Braising (40s @ 90°C) -> [40:00]
[40:00] -- Transition to Auto Keep-Warm (73°C)
```

| Phase | Duration | Target Pan Temp | Lid Target | Description |
| :--- | :---: | :---: | :---: | :--- |
| **Stage 1: Rapid Preheat** | 210 sec (3m 30s) | 105°C | 115°C | Steeper heating ramp to reach soaking temperature quickly. |
| **Stage 2: Fast Absorption** | 300 sec (5m 00s) | 107°C | 116°C | Shortened hydration phase. |
| **Stage 3: Rolling Boil** | 386 sec (6m 26s) | 110°C | 116°C | Extended high-power boil phase to compensate for shorter soaking. |
| **Stage 4: Gelatinization** | Dynamic (`0xFFFF`) | 112°C | 118°C | Full-power boil-off detection. |
| **Stage 5: Rapid Finish** | 40 sec | 90°C | 110°C | Minimal steam settling before chime. |
| **Completion** | — | 73°C | 78°C | Transitions automatically to `autokeepwarm`. |

---

### 3.3 Porridge (*Zhuzhou*, Menu `0x0003` - Default 1h 30m, Adjustable 40m–4h)
Gentle thermal curve strictly limited to 85°C–87°C to prevent starch boil-over:

```
[00:00] -- Gentle Ramp (400s @ 85°C) -> [06:40]
[06:40] -- Low-Temp Absorption (440s @ 85°C) -> [14:00]
[14:00] -- Slow Simmer (480s @ 86°C) -> [22:00]
[22:00] -- Steady Simmer (Dynamic @ 87°C, user duration) -> [Finish]
[Finish] -- Transition to Auto Keep-Warm (73°C)
```

| Phase | Duration | Target Pan Temp | Ambient Offset | Description |
| :--- | :---: | :---: | :---: | :--- |
| **Stage 1: Gentle Ramp** | 400 sec (6m 40s) | 85°C (`0x55`) | +22°C | Slow temperature rise to avoid sticking and early boil-over. |
| **Stage 2: Hydration** | 440 sec (7m 20s) | 85°C (`0x55`) | +25°C | Moderate heat soaking. |
| **Stage 3: Controlled Simmer** | 480 sec (8m 00s) | 86°C (`0x56`) | +32°C | Low bubbling without foaming up to the lid valve. |
| **Stage 4: Long Simmer** | Dynamic (`0xFFFF`) | 87°C (`0x57`) | +34°C | Sustained simmer for the remaining user-configured timer (up to 4 hours). |
| **Completion** | — | 73°C | — | Transitions to `autokeepwarm`. |

---

### 3.4 Keep Warm (*Baowen*, Menu `0x0004` - Up to 24 Hours)
* **Stage Curve (`0x0C`–`0x47`)**: Zeroed out (`0x00`).
* **Thermal Hold**: Single-stage closed-loop thermal regulation at **73°C** (`0x49`).
* **Lid Heater**: Modulated at **78°C** (`0x4E`) to prevent moisture from condensing on the underside of the lid and dripping back onto the food.
* **Duration**: Default 24 hours (`18:00`), adjustable down to 1 minute.

---

### 3.5 Cake (*Cake*, Menu `0x0100` - 60 Minutes)
* **Stage Curve (`0x0C`–`0x47`)**: Zeroed out (`0x00`).
* **Baking Hold**: Fixed steady temperature hold at **120°C** (`0x78`) using moderate induction pulses.
* **Keep-Warm**: **Disabled** (Byte `0x02` has bit 5 cleared). Cooker chimes and switches directly to idle `waiting` to prevent drying out or burning the cake.
* **Duration**: Default 60 minutes (`01:00`), adjustable between 40 min and 60 min.

---

### 3.6 Steam / Cooking (*Cooking*, Menu `0x0103` - 30 Minutes)
* **Stage Curve (`0x0C`–`0x47`)**: Zeroed out (`0x00`).
* **Steam Hold**: Full-power continuous boil at **100°C** (`0x64`).
* **Steam Vent**: Solenoid held open (Byte `0x02` bit 6 set).
* **Keep-Warm**: Disabled.
* **Duration**: Default 30 minutes (`00:1E`), adjustable between 10 min and 60 min.

---

### 3.7 Sushi Rice (*Sushi Rice*, Menu `0x0105` - 50 Minutes) [EXPERIMENTAL]

> [!WARNING]
> This is a custom synthesized profile demonstrating the MCU's custom profile engine (`Menu ID >= 0x0100`). It is tagged as **(Experimental)** across the Home Assistant UI, ESPHome YAML, and firmware.

Optimized specifically for short-grain Japanese sushi rice (*shari*): shorter soaking phase to prevent starch mushiness, strong boiling, and controlled steam braising for firm (*katame*) texture with distinct grains.

```
[00:00] -- Rapid Preheat (120s @ 105°C) -> [02:00]
[02:00] -- Controlled Absorption (180s @ 107°C) -> [05:00]
[05:00] -- Rolling Boil (320s @ 110°C) -> [10:20]
[10:20] -- High-Temp Boil-off (Dynamic @ 112°C, ~24m) -> [35:00]
[35:00] -- Dry Braising & Settle (900s / 15m @ 90°C) -> [50:00]
[50:00] -- Transition to Auto Keep-Warm (73°C)
```

| Phase | Duration | Target Pan Temp | Lid Target | Description |
| :--- | :---: | :---: | :---: | :--- |
| **Stage 1: Rapid Preheat** | 120 sec (2m 00s) | 105°C | 115°C | Quick temperature elevation to warm the pot evenly. |
| **Stage 2: Short Absorption** | 180 sec (3m 00s) | 107°C | 116°C | Shortened hydration so grains do not absorb excess water, preserving core firmness. |
| **Stage 3: Rolling Boil** | 320 sec (5m 20s) | 110°C | 116°C | Full-power induction boil to separate grains cleanly. |
| **Stage 4: Gelatinization** | Dynamic (`0xFFFF`) | 112°C | 118°C | Dynamic boil-off until water is absorbed and pan reaches 112°C. |
| **Stage 5: Dry Braising** | 900 sec (15m 00s) | 90°C | 110°C | Extended low-heat resting phase to dry the grain surface for vinegar dressing. |
| **Completion** | — | 73°C | 78°C | Transitions to `autokeepwarm`. |

---

### 3.8 Express Rice (*Express Rice*, Menu `0x0106` - 30 Minutes) [EXPERIMENTAL]

> [!WARNING]
> This profile targets the ~30-minute cooking times common to basic cookers on the European market. Because the soaking and hydration phases are compressed to the bare minimum, it is recommended to either:
> 1. Pre-soak rice in water for 15 minutes before cooking, or
> 2. Use with Jasmine / Basmati varieties (which naturally require less soaking than short-grain rice).

```
[00:00] -- Fast Preheat (90s @ 105°C) -> [01:30]
[01:30] -- Brief Hydration (120s @ 107°C) -> [03:30]
[03:30] -- Rolling Boil (300s @ 110°C) -> [08:30]
[08:30] -- High-Power Boil-off (Dynamic @ 112°C, ~15m 30s) -> [24:00]
[24:00] -- Fast Steam Settle (360s / 6m @ 90°C) -> [30:00]
[30:00] -- Transition to Auto Keep-Warm (73°C)
```

| Phase | Duration | Target Pan Temp | Lid Target | Description |
| :--- | :---: | :---: | :---: | :--- |
| **Stage 1: Fast Preheat** | 90 sec (1m 30s) | 105°C | 115°C | Rapid initial heat ramp to bring pot up to temperature immediately. |
| **Stage 2: Brief Absorption** | 120 sec (2m 00s) | 107°C | 116°C | Compressed soak phase. |
| **Stage 3: Rolling Boil** | 300 sec (5m 00s) | 110°C | 116°C | Full-power induction boil. |
| **Stage 4: High-Power Boil-off** | Dynamic (`0xFFFF`) | 112°C | 118°C | Vigorous boil until water is evaporated (~15.5m). |
| **Stage 5: Fast Settle** | 360 sec (6m 00s) | 90°C | 110°C | Short steam holding phase before ready chime. |
| **Completion** | — | 73°C | 78°C | Transitions to `autokeepwarm`. |

### 3.9 Constant-Temperature Hold Profiles: Sous-Vide & Chocolate Tempering (`yoghurt` template)

Because the MCU exposes no `set_temp`, `set_power`, or `set_pid` command, constant-temperature regulation is done by customizing the `yoghurt` (`0x0101`, `flags=0x09`, `cook_type=9`, `b10_11=0x0040`) hold table. The MCU's own 3-tick hysteresis loop (`0xa2a8` / `0xa522` for bottom IH, `0xa2ce` / `0xa546` for lid) cuts off heating whenever the NTC exceeds the Row 8 target temperature, with **no minimum temperature guard**.

| Preset | Menu ID | Bottom Cutoff (`0x67`) | Lid Cutoff (`0x5c`/`0x63`/`0x6a`) | IH PWM (`0x69`/`0x6b`) | Lid PWM (`0x5d`/32s) | Default / Range |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **Sous-Vide** | `0x0108` | **60 °C** (`0x3C`) | 60 °C | `3/16 s` (18.8%) | `5/32 s` (15.6%) | `02:00` (`00:30`–`24:00`) |
| **Chocolate Melt** | `0x0109` | **45 °C** (`0x2D`) | 45 °C | `2/16 s` (12.5%) | `2/32 s` (6.3%) | `00:45` (`00:10`–`04:00`) |
| **Chocolate Temper** | `0x010A` | **31 °C** (`0x1F`) | 31 °C | `1/32 s` (3.1%) | `0/32 s` (off) | `02:00` (`00:15`–`08:00`) |

> [!WARNING]
> Physical thermal mass matters for low-temperature holds. The bottom NTC reads the outer pan base through thick metal, and `0x1000031d` (IH power level) is fixed in the MCU. For chocolate tempering (31–32 °C), use a **water bath (bain-marie bowl)** and the smallest PWM burst (`1/32 s` or slower, e.g. `1/48 s`) with `lid_duty = 0` to avoid overshoot.

Generate any target temperature with:

```sh
uv run scripts/generate_custom_profile.py hold --preset sous_vide --menu-id 0x0108
uv run scripts/generate_custom_profile.py hold --preset chocolate_melt --menu-id 0x0109
uv run scripts/generate_custom_profile.py hold --preset chocolate_temper --menu-id 0x010A
```

#### Live Hardware Verification (2026-12-28)

Both tests used water already hot (~90 °C) from the preceding `Hotpot` run, sent via `down set_start`:

1. **`0x0108` (`sous_vide`, target 60 °C, `IH=3/16s`, `lid=5/32s`, 120 min)**:
   - Immediately accepted (`mode=running`, `err=off`), stepped through `Preheating` (rows 0–7, `dur=0`), and **locked onto `stage=Holding` (`0x08`)**.
   - Bottom pan stayed at **89–90 °C** (did not re-engage the IH coil since `90 °C > 60 °C`), confirming that the unwritten `row 8 col 2` (`l_adv`) byte in `0x1000040e` is **not** zero at runtime (`lid=88–89 °C` did not advance past Row 8).
2. **`0x010B` (target 95 °C, `IH=4/16s`, `lid=5/32s`, 10 min)**:
   - `t=0`: `temp=90.0 °C`, `lid=89.0 °C`, `rem=10.0 min`
   - `t=60s`: `temp=93.0 °C`, `lid=90.0 °C`, `stage=Holding`
   - `t=150s`: `temp=96.0 °C`, `lid=93.0 °C`, `rem=8.0 min`
   - `t=240s`: **`temp=96.0 °C`** (steady at target +1 °C), `lid=98.0 °C` (steam heating under closed lid), `rem=6.0 min`, `err=off`.
   - Stopped cleanly with `down set_func "end"`.

---

## 4. Python Profile Generator & Validator

A CLI helper script is available at [`scripts/generate_custom_profile.py`](../scripts/generate_custom_profile.py) to generate custom profiles and validate hex strings according to MCU firmware rules.

### 4.1 Running the Script

Use `uv run` to execute the script in the project environment:

```sh
# Show help and all available options
uv run scripts/generate_custom_profile.py --help
```

### 4.2 Validating Existing Profiles

Verify that a 242-character hex profile string satisfies length, CRC-16 checksum, and Menu ID requirements:

```sh
uv run scripts/generate_custom_profile.py validate "<HEX_PROFILE_STRING>"
```

To validate all known factory and experimental stock profiles at once:

```sh
uv run scripts/generate_custom_profile.py stock
```

### 4.3 Generating Custom Profiles

> [!IMPORTANT]
> The Menu ID must be $\ge \mathbf{0x0100}$ (256 decimal). Values between `0x0001` and `0x0004` are built-in MCU programs, and values between `0x0005` and `0x00FF` are reserved and will be rejected with MCU Error Code 7.

#### Example 1: Custom Steam / Cooking Profile (45 Minutes, No Keep-Warm)
```sh
uv run scripts/generate_custom_profile.py generate \
  --menu-id 0x0110 \
  --minutes 45 \
  --no-keepwarm
```

#### Example 2: Custom Rice Profile Based on Fine Rice Template (50 Minutes with Auto Keep-Warm)
```sh
uv run scripts/generate_custom_profile.py generate \
  --menu-id 0x0120 \
  --minutes 50 \
  --keepwarm \
  --template fine_rice
```

#### Example 3: Adjustable Duration Profile (30 min nominal, adjustable between 20 min and 60 min)
```sh
uv run scripts/generate_custom_profile.py generate \
  --menu-id 0x0130 \
  --minutes 30 \
  --min-minutes 20 \
  --max-minutes 60
```

### 4.4 Using Generated Profiles in ESPHome & Home Assistant

Once generated, you can trigger cooking with the custom profile string using:

1. **Home Assistant Action / Service**:
   Call `esphome.<node_name>_send_raw_command` with `down set_start "<PROFILE_HEX>"`:
   ```yaml
   action: esphome.xiaomi_rice_cooker_send_raw_command
   data:
     command: 'down set_start "011080002D00000000008002..."'
   ```

2. **ESPHome YAML Automations**:
   ```yaml
   on_...:
     - chunmi_cooker.start:
         profile: "011080002D00000000008002..."
   ```
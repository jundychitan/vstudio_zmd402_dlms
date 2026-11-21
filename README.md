# ZMD402 DLMS/COSEM Meter Reader (`zmd402_dlms`)

A Linux/ARM command-line application that communicates with **Landis+Gyr ZMD402** energy meters over the HDLC/DLMS protocol. Designed as a drop-in replacement for the proprietary MAP110 software, producing identical CSV output for Load Profile data.

## Supported Meters

| Serial Number | Firmware | LP1 Columns | LP Data Type |
|---|---|---|---|
| LGZ75159913 | B40 | 10 (8 data + DateTime + Status) | int32 (tag 0x05) |
| LGZ51222876 | B32 | 8 (6 data + DateTime + Status) | long64 (tag 0x14) |

## Target Platform

- **Hardware**: OrangePi (ARM Linux)
- **Build system**: Visual Studio 2026/v145 with VisualGDB and remote Linux builds over SSH
- **Compiler**: GCC on the configured Linux build host (`admin@192.168.88.55`)
- **OS**: Linux (uses POSIX serial/socket APIs)

---

## Build

The project uses a VisualGDB-generated Makefile. From the VisualGDB IDE:

1. Open `zmd402_dlms.sln` in Visual Studio with VisualGDB
2. Select Debug or Release configuration
3. Build → Build Solution

For a standalone native Linux build with GCC, GNU Make and libconfig development files installed:

```
make CONFIG=Debug
```

### Source Files

| File | Description |
|---|---|
| `zmd402_dlms.c` | Main application — CLI parsing, 11-step meter communication sequence |
| `dlms.c` / `dlms.h` | DLMS/COSEM protocol — PDU building, response parsing, LP data formatting |
| `hdlc.c` / `hdlc.h` | HDLC framing — SNRM/UA/DISC, I-frame segmentation, reassembly |
| `serial.c` / `serial.h` | Serial port I/O — open, read, write, HDLC frame reader (format-field based) |
| `transport.c` / `transport.h` | Transport abstraction — serial or TCP/IP, common read/write/frame API |
| `crc16.c` / `crc16.h` | CRC-16/CCITT (FCS-16) — table-driven, per ISO 13239 |
| `util.c` / `util.h` | Utilities — logging, hex dump, hex/bin conversion |
| `runtime_config.c` / `runtime_config.h` | External working-directory configuration |
| `output_paths.c` / `output_paths.h` | Bounded automatic/custom output filenames |
| `tests/tests.mak` | Offline regression tests, with no meter transport access |
| `lp_column_map.csv` | Manual multiplier map for LP column scaling (per meter firmware) |

---

## Usage
The active Visual Studio entry point is `zmd402_dlms.c`. The obsolete alternate `main.c` is not part of this migrated project.

- `-s PORT`: serial device (default `/dev/ttyS2`).
- `-b BAUD`: serial baud rate (default 9600).
- `-t HOST`: TCP host; `-p PORT`: TCP port (default 4059).
- `-1 START,END` / `-2 START,END`: read LP1 / LP2; range format `YYYY-MM-DD_HH:MM,YYYY-MM-DD_HH:MM`.
- `-c FILE`: firmware-specific column multiplier map, such as `lp_column_map.csv`.
- `-o DIR`: directory for automatically named report and LP files; provision it before running.
- `-O FILE`: custom LP1 filename; `-R FILE`: custom meter report filename.
- `-L FILE`: save buffered diagnostic output.
- `-n`: skip the full register snapshot; `-d`: enable discovery; `-v`: verbose; `-h`: help.

Example: `./zmd402_dlms -s /dev/ttyS2 -b 9600 -1 2026-03-04_16:00,2026-03-04_19:00 -c lp_column_map.csv -o out -L diagnostic.log`.
For TCP use `-t 192.168.88.10 -p 4059` instead of the serial options.

### Per-device working directory
Install the matching example from `config/` as `/etc/zmd402_dlms.cfg`, or set `ZMD402_DLMS_CONFIG` to an alternate absolute filename. The libconfig setting is:

- CP2B: `working_directory = "/projects";`
- Orange Pi: `working_directory = "/home/admin/projects";`

The configured directory must exist. Relative `-c`, `-o`, `-O`, `-R` and `-L` paths are resolved from it; absolute paths are unchanged. Explicit `-O`/`-R` names are relative to this root, not to `-o`. With no optional default runtime config, the caller's current directory is preserved. An explicitly selected missing config, malformed config or inaccessible root fails before transport access. Help does not require device configuration.

The actual `zmd402_dlms.cfg` is ignored by Git; `lp_column_map.csv` and device examples stay tracked. The map is distinct from the runtime config and its B32/B40 calibration values are preserved.

### Build and offline validation
The migrated solution uses Visual Studio 2026/v145 and VisualGDB, with native GCC over SSH on `admin@192.168.88.55`. Debug and Release build/upload settings both use `/tmp/VisualGDB/vstudio_zmd402_dlms`. Linux build dependencies are GCC, GNU Make, libm and libconfig development files. Devices need a compatible CPU/ABI, ELF loader and runtime libraries; directory settings alone do not establish one binary's compatibility across both devices.

After building, run `make -f tests/tests.mak CONFIG=Debug` and `make -f tests/tests.mak CONFIG=Release` on the Linux build host. Tests cover runtime configs, CRC/PDU/date handling, B32/B40 map scaling and LP decoding, filenames, report output and logging. They do not connect to meter hardware.

---

## Communication Sequence

The program executes an 11-step sequence that mirrors the MAP110 protocol flow:

### Step 1 — HDLC Link Setup (SNRM → UA)
Sends an SNRM frame to establish the HDLC data-link layer connection. Negotiates maximum info field sizes (default: 248 bytes send/receive) and window size (1). The meter responds with a UA frame containing the agreed parameters.

### Step 2 — DLMS Association (AARQ → AARE)
Sends an Application Association Request (AARQ) using **SN referencing** (Short Name, no ciphering). The AARQ uses application-context OID `2.16.756.5.8.1.2` (SN-referencing, no cipher). On success, the AARE response contains the **VAA name** (association base short name), which is used in Step 5b to locate the object list.

### Step 3 — Read Meter Serial + Type
Reads two SN objects:
- `SN_METER_SERIAL_1` (0xFD08) — octet-string containing the meter serial number (e.g. `LGZ75159913`)
- `SN_METER_SERIAL_2` (0xFF08) — visible-string containing the firmware type (e.g. `B40`, `B32`)

The meter type determines firmware-specific SN addresses for LP2 and is used as the section key when loading the column map.

### Step 4 — Read Firmware Identification
Reads `SN_FIRMWARE_ID` (0x3848) for additional firmware version info.

### Step 5 — Read Configuration Register
Reads `SN_CONFIG_REG` (0xC1C8) for meter configuration data.

### Step 5b — Read Association Object List
Reads the association SN `object_list` attribute (VAA name + 0x08). This returns all COSEM objects registered in the meter, with their Short Name base addresses, class IDs, and OBIS codes. The parsed list is used in Step 6b to look up scaler/unit SN addresses for LP register columns.

### Step 6 — Read LP Capture Object Definitions
Reads the Profile Generic `capture_objects` attribute for the selected LP profile. This defines the columns in the LP data: their OBIS codes, COSEM class IDs, and attribute indices.

LP1 uses fixed SN addresses for both firmware versions. LP2 uses firmware-dependent addresses:

| Profile | Firmware | Capture Attr SN | Entries SN | Buffer SN |
|---|---|---|---|---|
| LP1 | All | 0x6280 | 0x62A0 | 0x6278 |
| LP2 | B40 | 0x0A40 | 0x0A60 | 0x0A38 |
| LP2 | B32 | 0x0AB8 | 0x0AD8 | 0x0AB0 |

### Step 6b — Read Scaler/Unit for LP Columns
For each LP capture column that is a Register (class 3/4) or DemandRegister (class 5), looks up the object in the association list (Step 5b), computes the `scaler_unit` attribute SN address, and reads it. This provides per-column `scaler` (int8) and `unit` (DLMS enum) values used for display formatting.

After reading available scalers, `dlms_propagate_scalers()` fills in missing columns by inferring DLMS units from OBIS codes and copying the known scaler value.

### Step 7 — Read Meter Identification
Reads `SN_METER_ID` (0xFD00) for additional identification data.

### Step 8 — Object Tree Discovery (optional, `-d` flag)
When enabled, reads 6 batches of 45 SN objects each (270 total, addresses 0x0008–0x0870) to discover all meter registers. Used for debugging/exploration only.

### Step 9 — Read Instantaneous Values
Reads 8 instantaneous register values from predefined SN addresses (0x1CF0, 0x1DA8, 0x1E50, 0x25E8, 0x01F0, 0x35B8, 0x3648, 0x3AB0).

### Step 10 — Read Load Profile Data
Sends a **parameterized ReadRequest** with selective access (range descriptor) specifying the date-time range from `-s` to `-e`. The range descriptor uses clock object OBIS `0.0.1.0.0.255` as the restricting object.

The response is received as segmented HDLC I-frames, reassembled into a contiguous buffer (up to 64 KB). The LP parser:

1. Detects the struct element count from the first record
2. Writes the CSV header line using OBIS codes from capture definitions (with unit suffixes)
3. Applies column formatting (divider + decimal places) from either the **column map** (if provided via `-c`) or the **auto-detected scaler/unit** values
4. Outputs each record as a CSV row with scaled, formatted values

### Step 11 — Disconnect (DISC → UA)
Sends an HDLC DISC frame and waits for UA. Closes the transport. Handles SIGINT (Ctrl+C) gracefully — jumps to disconnect from wherever in the sequence.

---

## CSV Output Format
The active program writes the full register snapshot as `OBIS_Code,Description,Value,Unit` CSV. Automatic filenames are `<numeric-serial>_<timestamp>.csv` for meter reports and `<numeric-serial>_lp1_<end-date>.csv` / `_lp2_` for load profiles. Alphabetic prefixes such as `LGZ` are removed from these filenames, matching existing behavior.

LP files include meter serial, company, modem-time and meter-time metadata. Their data columns come from the capture definition and retain the original scaler/column-map logic, hex status formatting and duplicate-DateTime suppression. `-R` selects an explicit report filename; `-O` selects an explicit LP1 filename.

Diagnostic messages go to stderr and are buffered for `-L`. If a valid output filename cannot be opened, the existing stdout fallback is retained; oversized names are rejected rather than silently truncated.

---

## Column Multiplier Map (`-c` option)

The column map provides manual control over per-column scaling, overriding the automatic scaler-based computation. This is essential because different meter firmware versions use different scalers per column type, and the auto-detection may produce incorrect results.

### File Format

```
# Comments start with #
# Blank lines are ignored

[B40_LP1]
3,0.001,3,kW
4,0.01,2,Wh
9,0.001,3

[B32_LP1]
3,0.0001,4,kW
```

**Section headers**: `[FirmwareType_LPn]` — e.g. `[B40_LP1]`, `[B32_LP2]`

**Entry format**: `col_index,multiplier,dp,suffix`

| Field | Description |
|---|---|
| `col_index` | 0-based CSV column index. `3` = first data column after `#`, DateTime, Status |
| `multiplier` | Display value = raw_value × multiplier |
| `dp` | Number of decimal places for display |
| `suffix` | Unit suffix for header (e.g. `kW`, `Wh`, `varh`). Omit for no unit. |

### Included Map Values

The provided `lp_column_map.csv` contains verified multipliers for both supported meters:

#### B32 (LGZ51222876) LP1
All columns use uniform scaling: multiplier = 0.0001, 4 decimal places.

| Col | OBIS | Suffix | Multiplier | DP | Example: raw 300 → display |
|---|---|---|---|---|---|
| 3 | 1-1:1.5.0 | kW | 0.0001 | 4 | 0.0300 |
| 4 | 1-1:1.29.0 | kWh | 0.0001 | 4 | 0.0030 |
| 5 | 1-1:3.29.0 | kvarh | 0.0001 | 4 | 0.0000 |
| 6 | 1-1:2.5.0 | kW | 0.0001 | 4 | 0.0000 |
| 7 | 1-1:2.29.0 | kWh | 0.0001 | 4 | 0.0000 |
| 8 | 1-1:4.29.0 | kvarh | 0.0001 | 4 | 0.0010 |

#### B40 (LGZ75159913) LP1
Column types have different multipliers:

| Col | OBIS | Suffix | Multiplier | DP | Type |
|---|---|---|---|---|---|
| 3 | 1-1:1.5.0 | kW | 0.001 | 3 | demand |
| 4 | 1-1:1.8.0 | Wh | 0.01 | 2 | energy |
| 5 | 1-1:3.8.0 | varh | 0.01 | 2 | reactive energy |
| 6 | 1-1:2.5.0 | kW | 0.001 | 3 | demand |
| 7 | 1-1:2.8.0 | Wh | 0.01 | 2 | energy |
| 8 | 1-1:4.8.0 | varh | 0.01 | 2 | reactive energy |
| 9 | 1-1:13.5.0 | *(none)* | 0.001 | 3 | power factor |
| 10 | 1-1:3.5.0 | kvar | 0.001 | 3 | reactive demand |

### How It Works

When `-c` is specified:
1. After Step 3 identifies the meter firmware type, the map file is loaded
2. The section matching `[MeterType_LPn]` is selected (e.g. `[B40_LP1]`)
3. During LP data output (Step 10), for each column:
   - If a map entry exists: the raw value is multiplied by `multiplier`, displayed with `dp` decimal places, and the header uses the map's `suffix`
   - If no map entry exists: falls back to the auto-detected scaler/unit formatting

---

## Protocol Details

### HDLC Layer (IEC 62056-46)

- **Frame format**: Type A (`0xA000` | length)
- **Addressing**: Client=16 (`0x21`), Server=1 (`0x03`)
- **FCS**: CRC-16/CCITT (ISO 13239) with polynomial 0x8408 (reflected)
- **Frame types**: SNRM, UA, DISC, I-frame (segmented send/receive), RR
- **Segmentation**: Format field bit 11 indicates more segments follow; receiver sends RR to acknowledge
- **Frame boundary**: Uses format-field length (not 0x7E scanning) since DLMS HDLC does NOT use byte-stuffing

### DLMS/COSEM Layer

- **Referencing**: Short Name (SN) — all object access uses 16-bit short names
- **Application context**: SN-referencing, no ciphering (OID: `2.16.756.5.8.1.2`)
- **LLC headers**: Client→Server `E6 E6 00`, Server→Client `E6 E7 00`
- **PDU types**: ReadRequest (tag `0x05`), ReadResponse (tag `0x0C`)
- **Data types supported**: octet-string (`0x09`), visible-string (`0x0A`), int8 (`0x0F`), int16 (`0x10`), uint16 (`0x12`), int32 (`0x05`), uint32 (`0x06`), int64 (`0x14`), uint64 (`0x15`), enum (`0x16`), array (`0x01`), structure (`0x02`)
- **LP access**: Parameterized ReadRequest with selector=1 (range descriptor) using clock OBIS `0.0.1.0.0.255`

### OBIS Code Conventions

OBIS codes follow the `A-B:C.D.E` format where:
- **A** = medium (1 = electricity)
- **B** = channel (1 = single-phase total)
- **C** = measurement type (1=active+, 2=active-, 3=reactive+, 4=reactive-, 13=power factor, 96=status)
- **D** = processing (5=demand avg, 7=instantaneous, 8=cumulative energy, 29=LP energy interval)
- **E** = tariff/qualifier

DemandRegister (class 5) `last_average_value` (attribute 3) displays D+1 per MAP110 convention (e.g. raw `1.4.0` → header `1.5.0`).

### DLMS Unit Enum Values

| Value | Unit | Display (scaler > -2) | Display (scaler ≤ -2) |
|---|---|---|---|
| 27 | W | kW | kW |
| 28 | VA | kVA | kVA |
| 29 | var | kvar | kvar |
| 30 | Wh | kWh | Wh |
| 31 | VAh | kVAh | VAh |
| 32 | varh | kvarh | varh |
| 33 | A | A | A |
| 35 | V | V | V |
| 255 | unitless | *(none)* | *(none)* |

---

## Architecture

```
┌──────────────┐
│ zmd402_dlms.c │  CLI, 11-step sequence, SIGINT handling
└──────┬───────┘
       │ calls
       ▼
┌──────────────┐
│   dlms.c/h   │  DLMS PDU build/parse, LP formatting, column map
└──────┬───────┘
       │ calls
       ▼
┌──────────────┐
│   hdlc.c/h   │  HDLC framing, segmentation, reassembly (64KB buffer)
└──────┬───────┘
       │ calls
       ▼
┌────────────────┐
│ transport.c/h  │  Abstraction: serial or TCP
└──┬──────────┬──┘
   │          │
   ▼          ▼
┌────────┐ ┌─────────────┐
│serial.c│ │ TCP (socket) │
└───┬────┘ └──────┬──────┘
    │              │
    ▼              ▼
  /dev/ttyS2    HOST:PORT
```

### Data Flow (LP Read)

1. `main()` builds parameterized ReadRequest via `dlms_build_lp_request()`
2. `dlms_transact()` passes PDU to `hdlc_send_data()` → segments into I-frames → `transport_write()`
3. `hdlc_recv_data()` reassembles segmented I-frame responses into `ctx->reasm_buf` (up to 64KB)
4. `dlms_parse_lp_data()` decodes the ReadResponse array:
   - First record: auto-detect element count, write CSV header (OBIS + units), compute per-column divider/dp
   - Column map entries override divider/dp/suffix for matched columns
   - Each record: parse DLMS-typed elements, apply scaling, write CSV row
5. CSV output uses selected files (stdout fallback); logs/diagnostics go to stderr

---

## Error Handling

- **SIGINT (Ctrl+C)**: Sets `g_quit` flag; main loop checks between each step, jumps to clean HDLC disconnect
- **Transport errors**: All read/write functions return -1; propagated up to abort the current step
- **HDLC FCS errors**: Invalid frames are logged and discarded; the receive loop retries
- **DLMS data-access errors**: Logged per-item (choice tag 0x01); processing continues for remaining items
- **Missing scaler data**: Falls back to OBIS-based heuristic formatting via `derive_column_format()`
- **Missing column map**: Falls back to auto-detected scaler/unit formatting (no `-c` option required)
- **Reassembly overflow**: 64KB limit; logged and aborted if exceeded

---

## Logging

All diagnostic output goes to **stderr**:
- `log_msg()` — always printed (step progress, errors, summary info)
- `log_verbose()` — only with `-v` flag (detailed protocol traces)
- `hex_dump()` — only with `-v` flag (TX/RX frame hex dumps)

Normal output uses the selected files; stdout is retained as an output-open fallback.

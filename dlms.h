#ifndef DLMS_H
#define DLMS_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

/* LLC headers */
#define DLMS_LLC_CLIENT     "\xE6\xE6\x00"  /* client → server */
#define DLMS_LLC_SERVER     "\xE6\xE7\x00"  /* server → client */
#define DLMS_LLC_LEN        3

/* SN ReadRequest / ReadResponse tags */
#define DLMS_TAG_READ_REQ   0x05
#define DLMS_TAG_READ_RSP   0x0C

/* Known Short Names for ZMD402 (extracted from MAP110 log) */
#define SN_METER_SERIAL_1   0xFD08  /* serial number */
#define SN_METER_SERIAL_2   0xFF08  /* meter type */
#define SN_FIRMWARE_ID       0x3848  /* firmware identification */
#define SN_CONFIG_REG        0xC1C8  /* configuration register */
/* LP1 short names (Profile Generic base 0x6270) */
#define SN_LP1_CAPTURE_1     0x6280  /* LP1 capture object def (attr 3) */
#define SN_LP1_CAPTURE_2     0x62A0  /* LP1 entries_in_use (attr 7) */
#define SN_LP1_DATA          0x6278  /* LP1 buffer (attr 2) */

/* LP2 short names — B40 firmware (Profile Generic base 0x0A30) */
#define SN_LP2_CAPTURE_1_B40 0x0A40  /* LP2 capture object def (attr 3) */
#define SN_LP2_CAPTURE_2_B40 0x0A60  /* LP2 entries_in_use (attr 7) */
#define SN_LP2_DATA_B40      0x0A38  /* LP2 buffer (attr 2) */

/* LP2 short names — B32 firmware (Profile Generic base 0x0AA8) */
#define SN_LP2_CAPTURE_1_B32 0x0AB8  /* LP2 capture object def (attr 3) */
#define SN_LP2_CAPTURE_2_B32 0x0AD8  /* LP2 entries_in_use (attr 7) */
#define SN_LP2_DATA_B32      0x0AB0  /* LP2 buffer (attr 2) */

#define SN_LP_CAPTURE_3      0x2BC0  /* shared LP capture object def 3 */
#define SN_METER_ID          0xFD00  /* additional meter identification */

/* Max objects in the association object list */
#define DLMS_MAX_OBJECTS  400

/* ---- Meter-read (full register snapshot) ----------------------------- */
#define METER_REG_STR_MAX   64   /* max octet-string / visible-string stored */

typedef enum {
    GRP_IDENT,
    GRP_CLOCK,
    GRP_ENERGY_TOTAL,
    GRP_ENERGY_RATED,
    GRP_DEMAND,
    GRP_POWER_QUALITY,
    GRP_HARMONICS,
    GRP_LOSSES,
    GRP_DIAGNOSTICS,
    GRP_COMMUNICATION,
    GRP_CONSTANTS,
    GRP_UNKNOWN,
    GRP_COUNT            /* sentinel — number of groups */
} meter_group_t;

typedef struct {
    uint8_t  obis[6];
    uint16_t class_id;
    uint16_t base_sn;
    int64_t  raw_value;             /* numeric value (after parsing) */
    uint8_t  str_buf[METER_REG_STR_MAX]; /* octet / visible string bytes */
    int      str_len;               /* length of str_buf content */
    int8_t   scaler;
    uint8_t  unit;
    uint8_t  value_tag;             /* DLMS type tag of the value */
    uint8_t  has_value;
    uint8_t  has_scaler;
} meter_reg_t;

typedef struct {
    meter_reg_t reg[DLMS_MAX_OBJECTS];
    int         count;
} meter_read_t;

/* DLMS date-time structure */
typedef struct {
    uint16_t year;
    uint8_t  month;
    uint8_t  day;
    uint8_t  hour;
    uint8_t  minute;
    uint8_t  second;
} dlms_datetime_t;

/* Max PDU buffer */
#define DLMS_MAX_PDU    4096

/* ---- LP capture object definitions -------------------------------- */
#define LP_MAX_CAPTURE_OBJECTS  20

typedef struct {
    uint8_t  obis[6];       /* OBIS code (logical name) */
    uint16_t class_id;
    int8_t   attr_idx;
    int8_t   scaler;        /* from meter scaler_unit (0 if unknown) */
    uint8_t  unit;          /* DLMS unit enum (0 if unknown) */
} lp_capture_obj_t;

typedef struct {
    lp_capture_obj_t obj[LP_MAX_CAPTURE_OBJECTS];
    int count;
} lp_capture_def_t;

/* ---- Association SN object list ----------------------------------- */

typedef struct {
    uint16_t base_sn;
    uint16_t class_id;
    uint8_t  obis[6];
} dlms_obj_entry_t;

typedef struct {
    dlms_obj_entry_t obj[DLMS_MAX_OBJECTS];
    int count;
} dlms_obj_list_t;

/* ---- LP column multiplier map (manual override from CSV file) ----- */
#define LP_COL_MAP_MAX  20

typedef struct {
    int    col_index;       /* CSV column index (0-based), 3 = first data col */
    double multiplier;      /* raw * multiplier = display value */
    int    dp;              /* decimal places */
    char   suffix[16];      /* unit suffix, e.g. "kW", "Wh", "" for none */
} lp_col_map_entry_t;

typedef struct {
    lp_col_map_entry_t entries[LP_COL_MAP_MAX];
    int count;
} lp_col_map_t;

/*
 * Build AARQ PDU (including LLC header).
 * Returns total length of LLC + AARQ.
 */
size_t dlms_build_aarq(uint8_t *buf);

/*
 * Build SN ReadRequest for simple variable-name access.
 * Includes LLC header.
 * short_names: array of 16-bit short names.
 * count: number of short names.
 * Returns total length of LLC + ReadRequest.
 */
size_t dlms_build_read_request(uint8_t *buf, const uint16_t *short_names, int count);

/*
 * Build parameterized SN ReadRequest for Load Profile selective access.
 * Includes LLC header.
 * from/to: date-time range for selective access.
 * Returns total length.
 */
size_t dlms_build_lp_request(uint8_t *buf, uint16_t sn_addr,
                             const dlms_datetime_t *from,
                             const dlms_datetime_t *to);

/*
 * Encode a DLMS date-time (12 bytes) into buf.
 * dow, hundredths, deviation, status set to "not specified" defaults.
 * Returns 12.
 */
size_t dlms_encode_datetime(uint8_t *buf, const dlms_datetime_t *dt);

/*
 * Parse a DLMS date-time (12 bytes) from buf into dt.
 */
void dlms_decode_datetime(const uint8_t *buf, dlms_datetime_t *dt);

/*
 * Parse and display a ReadResponse.
 * data: raw info bytes (including LLC header from reassembled buffer).
 * len: total length.
 * For LP data, outputs CSV rows to the provided FILE*.
 * Returns 0 on success.
 */
int dlms_parse_read_response(const uint8_t *data, size_t len, FILE *csv_out);

/*
 * Parse CaptureObjects from a ReadResponse that includes the
 * CaptureObjects attribute as its first data item.
 * Populates cap with OBIS codes, class IDs, and attribute indices.
 * Returns number of capture objects found, or -1 on error.
 */
int dlms_parse_capture_objects(const uint8_t *data, size_t len,
                               lp_capture_def_t *cap);

/*
 * Parse LP (Load Profile) ReadResponse.
 * Auto-detects the struct element count from the first record.
 * If cap is non-NULL and matches the element count, uses OBIS codes
 * from the capture definition as CSV column headers; otherwise falls
 * back to generic names.
 * Returns number of records parsed, or -1 on error.
 */
int dlms_parse_lp_data(const uint8_t *data, size_t len, FILE *csv_out,
                       const lp_capture_def_t *cap,
                       const lp_col_map_t *col_map);

/*
 * Parse AARE response. Returns 0 if association accepted, -1 otherwise.
 */
int dlms_parse_aare(const uint8_t *data, size_t len);

/*
 * Parse CLI datetime string "YYYY-MM-DDThh:mm:ss" into dlms_datetime_t.
 * Returns 0 on success, -1 on parse error.
 */
int dlms_parse_datetime_str(const char *str, dlms_datetime_t *dt);

/*
 * Extract meter firmware type (e.g. "B32", "B40") from the Step 3
 * ReadResponse that contains SN_METER_SERIAL_1 + SN_METER_SERIAL_2.
 * Writes NUL-terminated string to type_buf.
 * Returns 0 on success, -1 if not found.
 */
int dlms_extract_meter_type(const uint8_t *data, size_t len,
                            char *type_buf, size_t type_buf_size);

/*
 * Extract meter serial number from the Step 3 ReadResponse.
 * The serial is the first data item (octet-string, null-padded).
 * Writes NUL-terminated printable string to serial_buf.
 * Returns 0 on success, -1 if not found.
 */
int dlms_extract_meter_serial(const uint8_t *data, size_t len,
                              char *serial_buf, size_t serial_buf_size);

/*
 * Extract VAA name (association SN base) from AARE response.
 * Returns 0 on success, -1 if not found.
 */
int dlms_parse_aare_vaa(const uint8_t *data, size_t len, uint16_t *vaa_name);

/*
 * Parse association SN object_list ReadResponse into obj_list.
 * Returns number of objects parsed, or -1 on error.
 */
int dlms_parse_object_list(const uint8_t *data, size_t len,
                           dlms_obj_list_t *list);

/*
 * Find the SN base address for an object identified by class_id + OBIS.
 * Returns 0 on success (base_sn populated), -1 if not found.
 */
int dlms_find_object_sn(const dlms_obj_list_t *list, uint16_t class_id,
                        const uint8_t obis[6], uint16_t *base_sn);

/*
 * Parse scaler_unit ReadResponse for N register columns.
 * col_indices[i] identifies which lp_cap->obj[] entry to update.
 * Each response item is struct(2) { scaler(int8), unit(enum) }.
 * Returns 0 on success.
 */
int dlms_parse_scaler_units(const uint8_t *data, size_t len,
                            lp_capture_def_t *cap,
                            const int *col_indices, int num_cols);

/*
 * Propagate scaler/unit from columns that have them to columns that don't.
 * For LP capture columns where the object_list lookup failed (unit==0),
 * this infers the DLMS unit from OBIS codes and copies the scaler from
 * any column that was successfully read.  ZMD402 meters use a consistent
 * scaler across all LP registers, so this is a safe heuristic.
 */
void dlms_propagate_scalers(lp_capture_def_t *cap);

/*
 * Load LP column multiplier map from CSV file.
 * Selects the section matching [meter_type_LPn], e.g. [B40_LP1].
 * Returns number of entries loaded, or -1 on error.
 */
int dlms_load_column_map(const char *filepath, const char *meter_type,
                         int lp_profile, lp_col_map_t *map);

#endif /* DLMS_H */

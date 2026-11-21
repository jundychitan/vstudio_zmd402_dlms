#include "dlms.h"
#include "util.h"

#include <stdio.h>
#include <string.h>
#include <math.h>

/* ------------------------------------------------------------------ */
/* BER length decoding (DLMS uses this for array counts etc.)           */
/* ------------------------------------------------------------------ */

static int ber_decode_length(const uint8_t **pp, const uint8_t *end, size_t *out)
{
    const uint8_t *p = *pp;
    if (p >= end) return -1;

    if (*p <= 0x7F) {
        *out = *p;
        *pp = p + 1;
        return 0;
    } else if (*p == 0x81) {
        if (p + 1 >= end) return -1;
        *out = p[1];
        *pp = p + 2;
        return 0;
    } else if (*p == 0x82) {
        if (p + 2 >= end) return -1;
        *out = (size_t)((p[1] << 8) | p[2]);
        *pp = p + 3;
        return 0;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* AARQ (fixed from MAP110 log — SN referencing, no ciphering)         */
/* ------------------------------------------------------------------ */

size_t dlms_build_aarq(uint8_t *buf)
{
    /* LLC + AARQ exactly as captured from MAP110 */
    static const uint8_t aarq[] = {
        /* LLC */
        0xE6, 0xE6, 0x00,
        /* AARQ APDU */
        0x60, 0x20,
        0x80, 0x02, 0x07, 0x80,                          /* protocol-version */
        0xA1, 0x09, 0x06, 0x07,                          /* application-context-name */
            0x60, 0x85, 0x74, 0x05, 0x08, 0x01, 0x02,   /* OID: SN referencing, no cipher */
        0xBE, 0x0F, 0x04, 0x0D,                          /* user-information */
            0x01, 0x00, 0x00, 0x00, 0x06,                /* InitiateRequest */
            0x5F, 0x04, 0x00, 0x1C, 0x13, 0x20,         /* proposed-conformance */
            0x00, 0x00                                    /* client-max-receive-pdu-size */
    };

    memcpy(buf, aarq, sizeof(aarq));
    return sizeof(aarq);
}

/* ------------------------------------------------------------------ */
/* SN ReadRequest                                                       */
/* ------------------------------------------------------------------ */

size_t dlms_build_read_request(uint8_t *buf, const uint16_t *short_names, int count)
{
    size_t pos = 0;
    int i;

    /* LLC header */
    buf[pos++] = 0xE6;
    buf[pos++] = 0xE6;
    buf[pos++] = 0x00;

    /* ReadRequest tag */
    buf[pos++] = DLMS_TAG_READ_REQ;

    /* Number of items */
    buf[pos++] = (uint8_t)count;

    /* Each item: 02 (variable-name choice) + 2-byte short name */
    for (i = 0; i < count; i++) {
        buf[pos++] = 0x02; /* variable-name */
        buf[pos++] = (uint8_t)((short_names[i] >> 8) & 0xFF);
        buf[pos++] = (uint8_t)(short_names[i] & 0xFF);
    }

    return pos;
}

/* ------------------------------------------------------------------ */
/* DLMS date-time encoding / decoding                                   */
/* ------------------------------------------------------------------ */

size_t dlms_encode_datetime(uint8_t *buf, const dlms_datetime_t *dt)
{
    buf[0]  = (uint8_t)((dt->year >> 8) & 0xFF);   /* year high */
    buf[1]  = (uint8_t)(dt->year & 0xFF);           /* year low */
    buf[2]  = dt->month;
    buf[3]  = dt->day;
    buf[4]  = 0xFF;         /* day-of-week: not specified */
    buf[5]  = dt->hour;
    buf[6]  = dt->minute;
    buf[7]  = dt->second;
    buf[8]  = 0x00;         /* hundredths */
    buf[9]  = 0x80;         /* deviation high: not specified */
    buf[10] = 0x00;         /* deviation low */
    buf[11] = 0xFF;         /* clock status: not specified */
    return 12;
}

void dlms_decode_datetime(const uint8_t *buf, dlms_datetime_t *dt)
{
    dt->year   = (uint16_t)((buf[0] << 8) | buf[1]);
    dt->month  = buf[2];
    dt->day    = buf[3];
    /* buf[4] = day-of-week, skip */
    dt->hour   = buf[5];
    dt->minute = buf[6];
    dt->second = buf[7];
}

/* ------------------------------------------------------------------ */
/* LP parameterized ReadRequest                                         */
/* ------------------------------------------------------------------ */

size_t dlms_build_lp_request(uint8_t *buf, uint16_t sn_addr,
                             const dlms_datetime_t *from,
                             const dlms_datetime_t *to)
{
    size_t pos = 0;

    /* LLC header */
    buf[pos++] = 0xE6;
    buf[pos++] = 0xE6;
    buf[pos++] = 0x00;

    /* ReadRequest */
    buf[pos++] = DLMS_TAG_READ_REQ;
    buf[pos++] = 0x01;     /* 1 item */

    /* Parameterized access (choice tag 04) */
    buf[pos++] = 0x04;

    /* Short name of LP profile generic object (buffer attribute) */
    buf[pos++] = (uint8_t)((sn_addr >> 8) & 0xFF);
    buf[pos++] = (uint8_t)(sn_addr & 0xFF);

    /* Selector = 1 (range descriptor) */
    buf[pos++] = 0x01;

    /* Range descriptor structure (4 elements) */
    buf[pos++] = 0x02;     /* structure tag */
    buf[pos++] = 0x04;     /* 4 elements */

    /* Element 1: restricting_object (structure of 4) */
    buf[pos++] = 0x02;     /* structure tag */
    buf[pos++] = 0x04;     /* 4 sub-elements */
    buf[pos++] = 0x12;     /* unsigned16 tag: class_id */
    buf[pos++] = 0x00;
    buf[pos++] = 0x08;     /* class_id = 8 (clock) */
    buf[pos++] = 0x09;     /* octet-string tag */
    buf[pos++] = 0x06;     /* length 6: OBIS code */
    buf[pos++] = 0x00; buf[pos++] = 0x00; buf[pos++] = 0x01;
    buf[pos++] = 0x00; buf[pos++] = 0x00; buf[pos++] = 0xFF; /* 0.0.1.0.0.255 */
    buf[pos++] = 0x0F;     /* integer8 tag: attribute_index */
    buf[pos++] = 0x02;     /* attribute 2 (value) */
    buf[pos++] = 0x12;     /* unsigned16 tag: data_index */
    buf[pos++] = 0x00;
    buf[pos++] = 0x00;     /* data_index = 0 */

    /* Element 2: from_value (date-time) */
    buf[pos++] = 0x09;     /* octet-string tag */
    buf[pos++] = 0x0C;     /* length 12 */
    pos += dlms_encode_datetime(buf + pos, from);

    /* Element 3: to_value (date-time) */
    buf[pos++] = 0x09;     /* octet-string tag */
    buf[pos++] = 0x0C;     /* length 12 */
    pos += dlms_encode_datetime(buf + pos, to);

    /* Element 4: selected_values (empty array = all columns) */
    buf[pos++] = 0x01;     /* array tag */
    buf[pos++] = 0x00;     /* 0 elements */

    return pos;
}

/* ------------------------------------------------------------------ */
/* AARE parser                                                          */
/* ------------------------------------------------------------------ */

int dlms_parse_aare(const uint8_t *data, size_t len)
{
    const uint8_t *p;
    const uint8_t *end;

    /* Skip LLC header (E6 E7 00) */
    if (len < DLMS_LLC_LEN) return -1;
    if (data[0] != 0xE6 || data[1] != 0xE7 || data[2] != 0x00) {
        log_msg("AARE: invalid LLC header");
        return -1;
    }

    p = data + DLMS_LLC_LEN;
    end = data + len;

    /* Check AARE tag (0x61) */
    if (p >= end || *p != 0x61) {
        log_msg("AARE: missing AARE tag (got 0x%02X)", *p);
        return -1;
    }
    p += 2; /* skip tag + length */

    /* Search for result field: A2 03 02 01 xx */
    while (p + 4 < end) {
        if (p[0] == 0xA2 && p[1] == 0x03 && p[2] == 0x02 && p[3] == 0x01) {
            uint8_t result = p[4];
            if (result == 0x00) {
                log_msg("DLMS association accepted");
                return 0;
            } else {
                log_msg("DLMS association REJECTED (result=%d)", result);
                return -1;
            }
        }
        p++;
    }

    log_msg("AARE: could not find result field");
    return -1;
}

/* ------------------------------------------------------------------ */
/* ReadResponse parser                                                  */
/* ------------------------------------------------------------------ */

int dlms_parse_read_response(const uint8_t *data, size_t len, FILE *csv_out)
{
    const uint8_t *p;
    const uint8_t *end;
    size_t offset;

    if (len < DLMS_LLC_LEN + 2) return -1;

    /* Find LLC header (could be at start of reassembled data) */
    offset = 0;
    if (data[0] == 0xE6 && data[1] == 0xE7 && data[2] == 0x00) {
        offset = DLMS_LLC_LEN;
    }

    p = data + offset;
    end = data + len;

    /* Check ReadResponse tag */
    if (*p != DLMS_TAG_READ_RSP) {
        log_verbose("ReadResponse: tag=0x%02X (expected 0x%02X)", *p, DLMS_TAG_READ_RSP);
        /* For LP block-transfer data, the continuation segments don't have tags */
    }
    p++; /* skip tag */

    /* Number of results */
    if (p >= end) return -1;
    uint8_t count = *p++;

    log_verbose("ReadResponse: %d data items", count);

    /* Walk through data items */
    while (p < end && count > 0) {
        uint8_t choice = *p;

        if (choice == 0x00) {
            /* Data: successfully read value */
            p++;
            uint8_t type_tag = *p++;

            switch (type_tag) {
                case 0x09: { /* octet-string */
                    uint8_t slen = *p++;
                    if (p + slen > end) break;

                    /* Check if this is a date-time (12 bytes) */
                    if (slen == 12 && csv_out) {
                        dlms_datetime_t dt;
                        dlms_decode_datetime(p, &dt);
                        fprintf(csv_out, "%04d-%02d-%02d %02d:%02d:%02d",
                                dt.year, dt.month, dt.day,
                                dt.hour, dt.minute, dt.second);
                    } else {
                        /* Print as string if printable, else hex */
                        int printable = 1;
                        size_t si;
                        for (si = 0; si < slen; si++) {
                            if (p[si] < 0x20 || p[si] > 0x7E) {
                                printable = 0;
                                break;
                            }
                        }
                        if (printable && slen > 0) {
                            log_msg("  String: %.*s", (int)slen, p);
                        } else {
                            char hbuf[512];
                            bin_to_hex(p, slen, hbuf, sizeof(hbuf));
                            log_msg("  OctetString[%d]: %s", slen, hbuf);
                        }
                    }
                    p += slen;
                    break;
                }
                case 0x0A: { /* visible-string */
                    uint8_t slen = *p++;
                    if (p + slen > end) break;
                    log_msg("  VisibleString: %.*s", (int)slen, p);
                    p += slen;
                    break;
                }
                case 0x05: { /* int32 (double-long) */
                    if (p + 4 > end) break;
                    int32_t val = (int32_t)((p[0] << 24) | (p[1] << 16) |
                                            (p[2] << 8) | p[3]);
                    if (csv_out) {
                        fprintf(csv_out, ",%d", val);
                    } else {
                        log_msg("  Int32: %d", val);
                    }
                    p += 4;
                    break;
                }
                case 0x06: { /* uint32 (double-long-unsigned) */
                    if (p + 4 > end) break;
                    uint32_t val = (uint32_t)((p[0] << 24) | (p[1] << 16) |
                                              (p[2] << 8) | p[3]);
                    if (csv_out) {
                        fprintf(csv_out, ",%u", val);
                    } else {
                        log_msg("  Uint32: %u", val);
                    }
                    p += 4;
                    break;
                }
                case 0x12: { /* uint16 */
                    if (p + 2 > end) break;
                    uint16_t val = (uint16_t)((p[0] << 8) | p[1]);
                    log_msg("  Uint16: %u", val);
                    p += 2;
                    break;
                }
                case 0x0F: { /* int8 */
                    if (p + 1 > end) break;
                    log_msg("  Int8: %d", (int8_t)p[0]);
                    p += 1;
                    break;
                }
                case 0x16: { /* enum (uint8) */
                    if (p + 1 > end) break;
                    log_msg("  Enum: %u", p[0]);
                    p += 1;
                    break;
                }
                case 0x14: { /* long64 (8 bytes) */
                    if (p + 8 > end) break;
                    if (csv_out) {
                        int64_t val = 0;
                        int bi;
                        for (bi = 0; bi < 8; bi++)
                            val = (val << 8) | p[bi];
                        fprintf(csv_out, ",%lld", (long long)val);
                    }
                    p += 8;
                    break;
                }
                case 0x01: { /* array */
                    size_t arr_count;
                    int ai;
                    if (ber_decode_length(&p, end, &arr_count) < 0) goto done;
                    log_verbose("  Array: %zu elements", arr_count);

                    /* Iterate array — expect structures for LP data */
                    for (ai = 0; ai < (int)arr_count && p < end; ai++) {
                        if (*p != 0x02) {
                            log_verbose("  Array elem %d: expected struct (02), got 0x%02X", ai, *p);
                            goto done;
                        }
                        p++; /* struct tag */
                        if (p >= end) goto done;
                        uint8_t sc = *p++; /* element count */
                        int si;

                        for (si = 0; si < sc && p < end; si++) {
                            uint8_t vt = *p++;
                            switch (vt) {
                                case 0x09: { /* octet-string */
                                    if (p >= end) goto done;
                                    uint8_t sl = *p++;
                                    if (p + sl > end) goto done;
                                    if (sl == 12 && csv_out) {
                                        dlms_datetime_t dts;
                                        dlms_decode_datetime(p, &dts);
                                        if (si > 0) fprintf(csv_out, ",");
                                        fprintf(csv_out, "%04d-%02d-%02d %02d:%02d:%02d",
                                                dts.year, dts.month, dts.day,
                                                dts.hour, dts.minute, dts.second);
                                    }
                                    p += sl;
                                    break;
                                }
                                case 0x06: /* uint32 */
                                    if (p + 4 > end) goto done;
                                    if (csv_out) {
                                        uint32_t v = (uint32_t)((p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3]);
                                        fprintf(csv_out, ",%u", v);
                                    }
                                    p += 4;
                                    break;
                                case 0x05: /* int32 */
                                    if (p + 4 > end) goto done;
                                    if (csv_out) {
                                        int32_t v = (int32_t)((p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3]);
                                        fprintf(csv_out, ",%d", v);
                                    }
                                    p += 4;
                                    break;
                                case 0x12: /* uint16 */
                                    if (p + 2 > end) goto done;
                                    if (csv_out) {
                                        uint16_t v = (uint16_t)((p[0]<<8)|p[1]);
                                        fprintf(csv_out, ",%u", v);
                                    }
                                    p += 2;
                                    break;
                                case 0x0F: /* int8 */
                                    if (p + 1 > end) goto done;
                                    if (csv_out) fprintf(csv_out, ",%d", (int8_t)p[0]);
                                    p += 1;
                                    break;
                                case 0x16: /* enum */
                                    if (p + 1 > end) goto done;
                                    if (csv_out) fprintf(csv_out, ",%u", p[0]);
                                    p += 1;
                                    break;
                                default:
                                    log_verbose("  LP struct elem: unknown type 0x%02X", vt);
                                    goto done;
                            }
                        }
                        if (csv_out) fprintf(csv_out, "\n");
                    }
                    goto done;
                }
                case 0x02: { /* structure (standalone) */
                    uint8_t elem_count = *p++;
                    log_verbose("  Structure with %d elements", elem_count);
                    continue;
                }
                default:
                    log_verbose("  Unknown type tag 0x%02X at offset %zu",
                                type_tag, (size_t)(p - data));
                    goto done;
            }
            count--;
        } else if (choice == 0x01) {
            /* Data access error */
            p++;
            if (p < end) {
                log_msg("  Data access error: %d", *p);
                p++;
            }
            count--;
        } else {
            /* Try to handle LP block data: structures of (datetime + values) */
            /* Structure tag 0x02 followed by element count 0x0A (10) */
            if (choice == 0x02 && csv_out) {
                uint8_t elem_count = p[1];
                p += 2;
                log_verbose("  LP structure: %d elements", elem_count);

                /* First element should be octet-string datetime */
                if (p < end && *p == 0x09) {
                    p++; /* tag */
                    uint8_t dlen = *p++;
                    if (dlen == 12 && p + 12 <= end) {
                        dlms_datetime_t dt;
                        dlms_decode_datetime(p, &dt);
                        fprintf(csv_out, "%04d-%02d-%02d %02d:%02d:%02d",
                                dt.year, dt.month, dt.day,
                                dt.hour, dt.minute, dt.second);
                        p += 12;
                    }
                }

                /* Remaining elements: numeric values */
                int ei;
                for (ei = 1; ei < elem_count && p < end; ei++) {
                    uint8_t vtype = *p++;
                    switch (vtype) {
                        case 0x06: /* uint32 */
                            if (p + 4 <= end) {
                                uint32_t v = (uint32_t)((p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3]);
                                fprintf(csv_out, ",%u", v);
                                p += 4;
                            }
                            break;
                        case 0x05: /* int32 */
                            if (p + 4 <= end) {
                                int32_t v = (int32_t)((p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3]);
                                fprintf(csv_out, ",%d", v);
                                p += 4;
                            }
                            break;
                        case 0x14: /* long64 */
                            if (p + 8 <= end) {
                                int64_t v = 0;
                                int bi;
                                for (bi = 0; bi < 8; bi++)
                                    v = (v << 8) | p[bi];
                                fprintf(csv_out, ",%lld", (long long)v);
                                p += 8;
                            }
                            break;
                        default:
                            log_verbose("  LP value: unknown type 0x%02X", vtype);
                            goto done;
                    }
                }
                fprintf(csv_out, "\n");
                /* Continue to next structure */
                continue;
            }

            /* Unknown — advance */
            log_verbose("  Unexpected choice 0x%02X at offset %zu",
                        choice, (size_t)(p - data));
            break;
        }
    }

done:
    if (csv_out) fflush(csv_out);
    return 0;
}

/* ------------------------------------------------------------------ */
/* CaptureObjects parser                                                */
/* ------------------------------------------------------------------ */

int dlms_parse_capture_objects(const uint8_t *data, size_t len,
                               lp_capture_def_t *cap)
{
    const uint8_t *p;
    const uint8_t *end;
    size_t offset, arr_count;
    int i;

    cap->count = 0;
    if (len < DLMS_LLC_LEN + 4) return -1;

    /* Skip LLC header */
    offset = 0;
    if (data[0] == 0xE6 && data[1] == 0xE7 && data[2] == 0x00)
        offset = DLMS_LLC_LEN;

    p = data + offset;
    end = data + len;

    /* ReadResponse tag + item count */
    if (p >= end || *p != DLMS_TAG_READ_RSP) return -1;
    p++;
    if (p >= end) return -1;
    p++; /* item count — we only parse the first item */

    /* First item: data-access-result = 0x00 (data) */
    if (p >= end || *p != 0x00) return -1;
    p++;

    /* Array tag */
    if (p >= end || *p != 0x01) return -1;
    p++;

    /* Array count (BER) */
    if (ber_decode_length(&p, end, &arr_count) < 0) return -1;
    if (arr_count > LP_MAX_CAPTURE_OBJECTS)
        arr_count = LP_MAX_CAPTURE_OBJECTS;

    /* Each element: struct(4) { class_id, logical_name, attr_idx, data_idx } */
    for (i = 0; i < (int)arr_count && p < end; i++) {
        if (p + 1 >= end || *p != 0x02) break; p++;
        if (*p != 4) break; p++;

        /* class_id: uint16 (tag 0x12) */
        if (p >= end || *p != 0x12) break; p++;
        if (p + 2 > end) break;
        cap->obj[i].class_id = (uint16_t)((p[0] << 8) | p[1]);
        p += 2;

        /* logical_name: octet-string(6) (tag 0x09, len 0x06) */
        if (p >= end || *p != 0x09) break; p++;
        if (p >= end || *p != 0x06) break; p++;
        if (p + 6 > end) break;
        memcpy(cap->obj[i].obis, p, 6);
        p += 6;

        /* attribute_index: int8 (tag 0x0F) */
        if (p >= end || *p != 0x0F) break; p++;
        if (p >= end) break;
        cap->obj[i].attr_idx = (int8_t)*p;
        p++;

        /* data_index: uint16 (tag 0x12) — skip */
        if (p >= end || *p != 0x12) break; p++;
        if (p + 2 > end) break;
        p += 2;

        cap->count = i + 1;
    }

    log_msg("CaptureObjects: %d columns detected", cap->count);
    for (i = 0; i < cap->count; i++) {
        uint8_t *o = cap->obj[i].obis;
        log_verbose("  col %d: class=%d attr=%d OBIS=%d-%d:%d.%d.%d",
                    i, cap->obj[i].class_id, cap->obj[i].attr_idx,
                    o[0], o[1], o[2], o[3], o[4]);
    }
    return cap->count;
}

/* ------------------------------------------------------------------ */
/* OBIS header formatting helper                                        */
/* ------------------------------------------------------------------ */

/* Compute adjusted D value for a capture object (shared by header + format) */
static uint8_t obis_adjusted_d(const lp_capture_obj_t *obj)
{
    uint8_t d = obj->obis[3];

    /* DemandRegister (class 5) attr 3 = last_average_value:
       MAP110 convention shows D+1  (e.g. 1.4.0 → 1.5.0) */
    if (obj->class_id == 5 && obj->attr_idx == 3)
        d++;

    /* Register (class 3) attr 11 = averaged instantaneous in LP2:
       MAP110 convention shows D-2  (e.g. 32.7.0 → 32.5.0) */
    if (obj->class_id == 3 && obj->attr_idx == 11 && d >= 2)
        d -= 2;

    return d;
}

/* Map DLMS unit enum + scaler to display suffix string.
   Energy units switch between base (Wh) and kilo (kWh) at scaler threshold -2:
   scaler <= -2  => base display (Wh, varh, VAh)
   scaler >  -2  => kilo display (kWh, kvarh, kVAh)
   Power units are always kilo (kW, kvar, kVA). */
static const char *dlms_unit_suffix(uint8_t unit, int8_t scaler)
{
    switch (unit) {
        case 27: return " [kW]";
        case 28: return " [kVA]";
        case 29: return " [kvar]";
        case 30: return (scaler > -2) ? " [kWh]"  : " [Wh]";
        case 31: return (scaler > -2) ? " [kVAh]" : " [VAh]";
        case 32: return (scaler > -2) ? " [kvarh]": " [varh]";
        case 33: return " [A]";
        case 35: return " [V]";
        default: return "";
    }
}

static void format_obis_header(const lp_capture_obj_t *obj, char *buf, size_t buflen)
{
    uint8_t d = obis_adjusted_d(obj);
    const char *suffix = "";
    int n;

    if (obj->obis[2] == 96) {
        suffix = " [hex]";
    } else if (obj->unit != 0) {
        /* Use actual unit + scaler from meter */
        suffix = dlms_unit_suffix(obj->unit, obj->scaler);
    } else {
        /* Fallback: derive unit suffix from OBIS C and D values */
        uint8_t c = obj->obis[2];
        if ((c == 1 || c == 2) && d == 5) {
            suffix = " [kW]";
        } else if ((c == 3 || c == 4) && d == 5) {
            suffix = " [kvar]";
        } else if ((c == 1 || c == 2) && (d == 8 || d == 29)) {
            suffix = " [Wh]";
        } else if ((c == 3 || c == 4) && (d == 8 || d == 29)) {
            suffix = " [varh]";
        } else if ((c == 32 || c == 52 || c == 72) && d == 5) {
            suffix = " [V]";
        } else if ((c == 31 || c == 51 || c == 71 || c == 91) && d == 5) {
            suffix = " [A]";
        }
    }

    n = snprintf(buf, buflen, "%d-%d:%d.%d.%d",
                 obj->obis[0], obj->obis[1], obj->obis[2], d, obj->obis[4]);
    if (n > 0 && (size_t)n < buflen)
        snprintf(buf + n, buflen - n, "%s", suffix);
}

/* ------------------------------------------------------------------ */
/* Per-column scaling derivation                                        */
/* divider > 0 : numeric, output as value/divider with 'decimals' dp    */
/* divider == 0: hex format (status register)                           */
/* divider < 0 : no scaling (raw integer)                               */
/* ------------------------------------------------------------------ */

static void derive_column_format(const lp_capture_obj_t *obj,
                                 double *divider, int *decimals)
{
    /* Default: raw integer */
    *divider  = -1.0;
    *decimals = 0;

    /* Status register: always hex */
    if (obj->obis[2] == 96) {
        *divider = 0.0;
        return;
    }

    if (obj->unit != 0) {
        /* Use actual scaler + unit from meter.
           MAP110 convention:
           - Power (W/VA/var): always kilo prefix. dp = 3 - scaler.
           - Energy (Wh/VAh/varh) with scaler > -2: kilo prefix. dp = 3 - scaler.
           - Energy (Wh/VAh/varh) with scaler <= -2: base unit. dp = -scaler.
           - Other: unchanged. */
        double display_factor = 1.0;
        int    dp = 0;
        int    s  = (int)obj->scaler;

        switch (obj->unit) {
            case 27: case 28: case 29:              /* W / VA / var -> kW / kVA / kvar */
                display_factor = 1000.0;
                dp = 3 - s;
                break;
            case 30: case 31: case 32:              /* Wh / VAh / varh */
                if (s > -2) {
                    display_factor = 1000.0;        /* kWh / kVAh / kvarh */
                    dp = 3 - s;
                } else {
                    display_factor = 1.0;           /* Wh / VAh / varh   */
                    dp = -s;
                }
                break;
            case 33: display_factor = 1.0; dp = 2; break;  /* A  */
            case 35: display_factor = 1.0; dp = 1; break;  /* V  */
            case 255: display_factor = 1.0; dp = 3; break; /* unitless */
            default:  display_factor = 1.0; dp = 0; break;
        }

        *divider  = display_factor * pow(10.0, -(double)obj->scaler);
        *decimals = dp;
    } else {
        /* Fallback: OBIS-based heuristic */
        uint8_t c = obj->obis[2];
        uint8_t d = obis_adjusted_d(obj);
        uint8_t e = obj->obis[4];

        if ((c == 1 || c == 2) && d == 5) {
            *divider = 1000.0; *decimals = 3;
        } else if ((c == 3 || c == 4) && d == 5) {
            *divider = 1000.0; *decimals = 3;
        } else if ((c == 1 || c == 2) && (d == 8 || d == 29)) {
            *divider = 100.0; *decimals = 2;
        } else if ((c == 3 || c == 4) && (d == 8 || d == 29)) {
            *divider = 100.0; *decimals = 2;
        } else if ((c == 32 || c == 52 || c == 72) && d == 5) {
            *divider = 10.0; *decimals = 1;
        } else if ((c == 31 || c == 51 || c == 71 || c == 91) && d == 5) {
            *divider = 100.0; *decimals = 2;
        } else if (c == 13 && d == 5) {
            *divider = 1000.0; *decimals = 3;
        } else if (d == 7 && e == 128) {
            *divider = 1000.0; *decimals = 3;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Scaler propagation for incomplete object lists                       */
/* ------------------------------------------------------------------ */

void dlms_propagate_scalers(lp_capture_def_t *cap)
{
    int8_t known_scaler = 0;
    int    have_scaler  = 0;
    int    ci, propagated = 0;

    /* Find any column with a valid scaler */
    for (ci = 0; ci < cap->count; ci++) {
        if (cap->obj[ci].unit != 0) {
            known_scaler = cap->obj[ci].scaler;
            have_scaler  = 1;
            break;
        }
    }
    if (!have_scaler) return;

    /* Propagate to columns that still lack a scaler (unit == 0) */
    for (ci = 0; ci < cap->count; ci++) {
        uint8_t c, d, inferred_unit;
        if (cap->obj[ci].unit != 0) continue;  /* already has scaler */

        c = cap->obj[ci].obis[2];
        d = obis_adjusted_d(&cap->obj[ci]);
        inferred_unit = 0;

        /* Infer DLMS unit from OBIS C and adjusted-D */
        if ((c == 1 || c == 2 || c == 9 || c == 10) && d == 5)
            inferred_unit = 27;   /* W  */
        else if ((c == 3 || c == 4) && d == 5)
            inferred_unit = 29;   /* var */
        else if ((c == 1 || c == 2 || c == 9 || c == 10) &&
                 (d == 8 || d == 29))
            inferred_unit = 30;   /* Wh */
        else if ((c == 3 || c == 4) && (d == 8 || d == 29))
            inferred_unit = 32;   /* varh */
        else if (c == 13)
            inferred_unit = 255;  /* unitless (power factor) */
        else if ((c == 32 || c == 52 || c == 72) && (d == 5 || d == 7))
            inferred_unit = 35;   /* V */
        else if ((c == 31 || c == 51 || c == 71 || c == 91) &&
                 (d == 5 || d == 7))
            inferred_unit = 33;   /* A */

        if (inferred_unit != 0) {
            cap->obj[ci].scaler = known_scaler;
            cap->obj[ci].unit   = inferred_unit;
            propagated++;
        }
    }

    if (propagated > 0)
        log_msg("  Propagated scaler=%d to %d columns",
                known_scaler, propagated);
}

/* ------------------------------------------------------------------ */
/* Column map lookup helper                                             */
/* ------------------------------------------------------------------ */

static const lp_col_map_entry_t *col_map_find(const lp_col_map_t *map,
                                              int csv_col)
{
    int i;
    if (!map) return NULL;
    for (i = 0; i < map->count; i++) {
        if (map->entries[i].col_index == csv_col)
            return &map->entries[i];
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* LP data parser (specialized for block-transfer reassembled data)     */
/* ------------------------------------------------------------------ */

int dlms_parse_lp_data(const uint8_t *data, size_t len, FILE *csv_out,
                       const lp_capture_def_t *cap,
                       const lp_col_map_t *col_map)
{
    const uint8_t *p;
    const uint8_t *end;
    size_t offset;
    size_t arr_count;
    int rec_num = 0;
    int rows_written = 0;
    int elem_count = 0;  /* detected from first record */
    double col_div[LP_MAX_CAPTURE_OBJECTS];  /* per-column divider */
    int    col_dp[LP_MAX_CAPTURE_OBJECTS];   /* per-column decimal places */
    int    use_fmt = 0;  /* 1 when col_div/col_dp are valid */
    uint8_t prev_dt[12];  /* previous row DateTime for duplicate detection */
    int     have_prev_dt = 0;

    if (!csv_out || len < DLMS_LLC_LEN + 4) return -1;

    /* Skip LLC header if present */
    offset = 0;
    if (data[0] == 0xE6 && data[1] == 0xE7 && data[2] == 0x00)
        offset = DLMS_LLC_LEN;

    p = data + offset;
    end = data + len;

    /* Skip ReadResponse tag + count */
    if (p >= end) return -1;
    if (*p == DLMS_TAG_READ_RSP) p++;
    if (p >= end) return -1;
    p++; /* item count */

    /* data-access-result: 0x00 = data */
    if (p >= end) return -1;
    if (*p == 0x00) {
        p++;
    } else {
        log_msg("LP: data-access-result = 0x%02X (expected data)", *p);
        return -1;
    }

    /* Expect array tag (0x01) */
    if (p >= end || *p != 0x01) {
        log_msg("LP: expected array tag, got 0x%02X", p < end ? *p : 0);
        return -1;
    }
    p++;

    /* Decode array length (BER) */
    if (ber_decode_length(&p, end, &arr_count) < 0) {
        log_msg("LP: cannot decode array length");
        return -1;
    }

    log_msg("LP: %zu records in response", arr_count);

    /* Parse each struct record — element count auto-detected */
    for (rec_num = 0; rec_num < (int)arr_count && p < end; rec_num++) {
        uint8_t sc;
        int ei;

        /* struct tag (0x02) */
        if (p + 1 >= end || *p != 0x02) {
            log_verbose("LP rec %d: expected struct (0x02), got 0x%02X",
                        rec_num, p < end ? *p : 0);
            break;
        }
        p++;
        sc = *p++;

        /* First record: detect element count and write CSV header */
        if (rec_num == 0) {
            elem_count = sc;
            log_msg("LP: struct has %d elements per record", elem_count);
            if (cap && cap->count == elem_count) {
                /* Use OBIS codes from CaptureObjects + compute scaling */
                for (ei = 0; ei < elem_count; ei++) {
                    char hdr[48];
                    int csv_col = ei + 1;
                    const lp_col_map_entry_t *me = col_map_find(col_map, csv_col);
                    if (me) {
                        /* Column map override: OBIS + map suffix */
                        uint8_t d = obis_adjusted_d(&cap->obj[ei]);
                        int n = snprintf(hdr, sizeof(hdr), "%d-%d:%d.%d.%d",
                                         cap->obj[ei].obis[0], cap->obj[ei].obis[1],
                                         cap->obj[ei].obis[2], d, cap->obj[ei].obis[4]);
                        if (me->suffix[0] && n > 0 && (size_t)n < sizeof(hdr))
                            snprintf(hdr + n, sizeof(hdr) - n, " [%s]", me->suffix);
                        col_div[ei] = 1.0 / me->multiplier;
                        col_dp[ei]  = me->dp;
                    } else {
                        format_obis_header(&cap->obj[ei], hdr, sizeof(hdr));
                        derive_column_format(&cap->obj[ei],
                                             &col_div[ei], &col_dp[ei]);
                    }
                    fprintf(csv_out, "%s%s", ei ? "," : "", hdr);
                }
                use_fmt = 1;
            } else {
                /* Generic fallback */
                fprintf(csv_out, "DateTime,Status");
                for (ei = 2; ei < elem_count; ei++)
                    fprintf(csv_out, ",ch%d", ei - 1);
            }
            fprintf(csv_out, "\n");
        } else if (sc != elem_count) {
            log_verbose("LP rec %d: element count changed (%d vs %d)",
                        rec_num, sc, elem_count);
            break;
        }

        /* Peek at first element: if it is a 12-byte DateTime that matches
           the previous row, skip this duplicate record entirely. */
        {
            const uint8_t *peek = p;
            if (peek < end && *peek == 0x09) {
                peek++;
                if (peek < end && *peek == 12 && peek + 1 + 12 <= end) {
                    const uint8_t *dt_bytes = peek + 1;
                    if (have_prev_dt && memcmp(dt_bytes, prev_dt, 12) == 0) {
                        /* Duplicate row — skip all elements */
                        log_verbose("LP rec %d: duplicate DateTime, skipping",
                                    rec_num);
                        for (ei = 0; ei < sc && p < end; ei++) {
                            uint8_t vt = *p++;
                            switch (vt) {
                                case 0x09: if (p < end) { uint8_t sl = *p++; p += sl; } break;
                                case 0x06: case 0x05: p += 4; break;
                                case 0x14: case 0x15: p += 8; break;
                                case 0x12: case 0x10: p += 2; break;
                                case 0x11: case 0x0F: case 0x16: p += 1; break;
                                default: goto done;
                            }
                        }
                        continue;  /* next record */
                    }
                    /* Save this DateTime for next comparison */
                    memcpy(prev_dt, dt_bytes, 12);
                    have_prev_dt = 1;
                }
            }
        }

        /* Parse each element by its DLMS type tag */
        for (ei = 0; ei < sc && p < end; ei++) {
            const char *sep = ei ? "," : "";
            uint8_t vt = *p++;
            switch (vt) {
                case 0x09: { /* octet-string */
                    uint8_t sl;
                    if (p >= end) goto done;
                    sl = *p++;
                    if (p + sl > end) goto done;
                    if (sl == 12) {
                        dlms_datetime_t dt;
                        dlms_decode_datetime(p, &dt);
                        fprintf(csv_out, "%s%04d-%02d-%02d %02d:%02d:%02d",
                                sep,
                                dt.year, dt.month, dt.day,
                                dt.hour, dt.minute, dt.second);
                    } else {
                        size_t si;
                        fprintf(csv_out, "%s", sep);
                        for (si = 0; si < sl; si++)
                            fprintf(csv_out, "%02X", p[si]);
                    }
                    p += sl;
                    break;
                }
                case 0x06: { /* uint32 */
                    uint32_t v;
                    if (p + 4 > end) goto done;
                    v = (uint32_t)((p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3]);
                    if (use_fmt && col_div[ei] == 0.0)
                        fprintf(csv_out, "%s%08X", sep, v);  /* hex */
                    else if (use_fmt && col_div[ei] > 0)
                        fprintf(csv_out, "%s%.*f", sep, col_dp[ei],
                                (double)v / col_div[ei]);
                    else
                        fprintf(csv_out, "%s%u", sep, v);
                    p += 4;
                    break;
                }
                case 0x05: { /* int32 */
                    int32_t v;
                    if (p + 4 > end) goto done;
                    v = (int32_t)((p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3]);
                    if (use_fmt && col_div[ei] == 0.0)
                        fprintf(csv_out, "%s%08X", sep, (uint32_t)v);
                    else if (use_fmt && col_div[ei] > 0)
                        fprintf(csv_out, "%s%.*f", sep, col_dp[ei],
                                (double)v / col_div[ei]);
                    else
                        fprintf(csv_out, "%s%d", sep, v);
                    p += 4;
                    break;
                }
                case 0x14: { /* int64 (long64) */
                    int64_t v = 0;
                    int bi;
                    if (p + 8 > end) goto done;
                    for (bi = 0; bi < 8; bi++) v = (v << 8) | p[bi];
                    if (use_fmt && col_div[ei] > 0)
                        fprintf(csv_out, "%s%.*f", sep, col_dp[ei],
                                (double)v / col_div[ei]);
                    else
                        fprintf(csv_out, "%s%lld", sep, (long long)v);
                    p += 8;
                    break;
                }
                case 0x15: { /* uint64 (long64-unsigned) */
                    uint64_t v = 0;
                    int bi;
                    if (p + 8 > end) goto done;
                    for (bi = 0; bi < 8; bi++) v = (v << 8) | p[bi];
                    if (use_fmt && col_div[ei] > 0)
                        fprintf(csv_out, "%s%.*f", sep, col_dp[ei],
                                (double)v / col_div[ei]);
                    else
                        fprintf(csv_out, "%s%llu", sep, (unsigned long long)v);
                    p += 8;
                    break;
                }
                case 0x12: { /* uint16 */
                    uint16_t v;
                    if (p + 2 > end) goto done;
                    v = (uint16_t)((p[0]<<8)|p[1]);
                    fprintf(csv_out, ",%u", v);
                    p += 2;
                    break;
                }
                case 0x11: { /* uint8 */
                    if (p + 1 > end) goto done;
                    fprintf(csv_out, ",%u", p[0]);
                    p += 1;
                    break;
                }
                case 0x0F: { /* int8 */
                    if (p + 1 > end) goto done;
                    fprintf(csv_out, ",%d", (int8_t)p[0]);
                    p += 1;
                    break;
                }
                case 0x10: { /* int16 */
                    int16_t v;
                    if (p + 2 > end) goto done;
                    v = (int16_t)((p[0]<<8)|p[1]);
                    fprintf(csv_out, ",%d", v);
                    p += 2;
                    break;
                }
                case 0x16: { /* enum (uint8) */
                    if (p + 1 > end) goto done;
                    fprintf(csv_out, ",%u", p[0]);
                    p += 1;
                    break;
                }
                default:
                    log_verbose("LP rec %d elem %d: unknown type 0x%02X",
                                rec_num, ei, vt);
                    goto done;
            }
        }
        fprintf(csv_out, "\n");
        rows_written++;
    }

done:
    fflush(csv_out);
    log_msg("LP: parsed %d records (%d rows written, %d duplicates skipped)",
            rec_num, rows_written, rec_num - rows_written);
    return rows_written;
}

/* ------------------------------------------------------------------ */
/* Meter type extraction from Step 3 ReadResponse                       */
/* ------------------------------------------------------------------ */

int dlms_extract_meter_type(const uint8_t *data, size_t len,
                            char *type_buf, size_t type_buf_size)
{
    /*
     * Step 3 ReadResponse (SN_METER_SERIAL_1 + SN_METER_SERIAL_2):
     *   E6 E7 00 0C 02
     *   00 09 10 <16 bytes serial>
     *   00 0A 03 <3 bytes firmware type, e.g. "B32" or "B40">
     *
     * Walk through to find the visible-string (tag 0x0A) item.
     */
    const uint8_t *p, *end;
    size_t offset = 0;
    uint8_t count;
    int item;

    type_buf[0] = '\0';
    if (len < DLMS_LLC_LEN + 4 || type_buf_size < 2) return -1;

    if (data[0] == 0xE6 && data[1] == 0xE7 && data[2] == 0x00)
        offset = DLMS_LLC_LEN;

    p = data + offset;
    end = data + len;

    /* ReadResponse tag + count */
    if (p >= end || *p != DLMS_TAG_READ_RSP) return -1;
    p++;
    if (p >= end) return -1;
    count = *p++;

    /* Walk data items looking for visible-string */
    for (item = 0; item < count && p < end; item++) {
        uint8_t choice = *p++;
        if (choice == 0x00) {
            /* data (success) */
            if (p >= end) return -1;
            uint8_t tag = *p++;
            if (tag == 0x0A) {
                /* visible-string — this is the firmware type */
                if (p >= end) return -1;
                uint8_t slen = *p++;
                if (p + slen > end) return -1;
                size_t cpy = (slen < type_buf_size - 1) ? slen : type_buf_size - 1;
                memcpy(type_buf, p, cpy);
                type_buf[cpy] = '\0';
                log_msg("Meter firmware type: %s", type_buf);
                return 0;
            } else if (tag == 0x09) {
                /* octet-string — skip */
                if (p >= end) return -1;
                uint8_t slen = *p++;
                if (p + slen > end) return -1;
                p += slen;
            } else {
                /* Skip other types — hard to know size, bail */
                return -1;
            }
        } else if (choice == 0x01) {
            /* data-access-result (error) — skip 1 byte */
            p++;
        } else {
            return -1;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* Meter serial number extraction from Step 3 ReadResponse               */
/* ------------------------------------------------------------------ */

int dlms_extract_meter_serial(const uint8_t *data, size_t len,
                              char *serial_buf, size_t serial_buf_size)
{
    const uint8_t *p, *end;
    size_t offset = 0, si, cpy;

    serial_buf[0] = '\0';
    if (len < DLMS_LLC_LEN + 4 || serial_buf_size < 2) return -1;

    if (data[0] == 0xE6 && data[1] == 0xE7 && data[2] == 0x00)
        offset = DLMS_LLC_LEN;

    p = data + offset;
    end = data + len;

    /* ReadResponse tag + count */
    if (p >= end || *p != DLMS_TAG_READ_RSP) return -1;
    p++;
    if (p >= end) return -1;
    p++;  /* count */

    /* First item: data-access-result = 0x00, then octet-string (0x09) */
    if (p >= end || *p != 0x00) return -1;
    p++;
    if (p >= end || *p != 0x09) return -1;
    p++;
    if (p >= end) return -1;
    {
        uint8_t slen = *p++;
        if (p + slen > end) return -1;
        /* Copy printable characters, stop at first null/non-printable */
        cpy = (slen < serial_buf_size - 1) ? slen : serial_buf_size - 1;
        for (si = 0; si < cpy; si++) {
            if (p[si] >= 0x20 && p[si] <= 0x7E)
                serial_buf[si] = (char)p[si];
            else
                break;
        }
        serial_buf[si] = '\0';
    }
    return (serial_buf[0] != '\0') ? 0 : -1;
}

/* ------------------------------------------------------------------ */
/* Generic DLMS data element skipper                                     */
/* Advances *pp past one complete data element. Returns 0 or -1.        */
/* ------------------------------------------------------------------ */

static int dlms_skip_element(const uint8_t **pp, const uint8_t *end)
{
    uint8_t tag;
    if (*pp >= end) return -1;
    tag = *(*pp)++;

    switch (tag) {
        case 0x00: return 0;                          /* null-data */
        case 0x01: {                                  /* array */
            size_t cnt, i;
            if (ber_decode_length(pp, end, &cnt) < 0) return -1;
            for (i = 0; i < cnt; i++)
                if (dlms_skip_element(pp, end) < 0) return -1;
            return 0;
        }
        case 0x02: {                                  /* structure */
            uint8_t cnt, i;
            if (*pp >= end) return -1;
            cnt = *(*pp)++;
            for (i = 0; i < cnt; i++)
                if (dlms_skip_element(pp, end) < 0) return -1;
            return 0;
        }
        case 0x03:                                    /* boolean */
        case 0x0F:                                    /* int8 */
        case 0x11:                                    /* uint8 */
        case 0x16:                                    /* enum */
            if (*pp + 1 > end) return -1;
            (*pp) += 1; return 0;
        case 0x10:                                    /* int16 */
        case 0x12:                                    /* uint16 */
            if (*pp + 2 > end) return -1;
            (*pp) += 2; return 0;
        case 0x05:                                    /* int32 */
        case 0x06:                                    /* uint32 */
        case 0x17:                                    /* float32 */
            if (*pp + 4 > end) return -1;
            (*pp) += 4; return 0;
        case 0x14:                                    /* int64 */
        case 0x15:                                    /* uint64 */
        case 0x18:                                    /* float64 */
            if (*pp + 8 > end) return -1;
            (*pp) += 8; return 0;
        case 0x04:                                    /* bit-string */
        case 0x09:                                    /* octet-string */
        case 0x0A: {                                  /* visible-string */
            size_t slen;
            if (ber_decode_length(pp, end, &slen) < 0) return -1;
            if (*pp + slen > end) return -1;
            (*pp) += slen; return 0;
        }
        default:
            return -1;  /* unknown type — cannot skip */
    }
}

/* ------------------------------------------------------------------ */
/* AARE VAA name extraction                                             */
/* ------------------------------------------------------------------ */

int dlms_parse_aare_vaa(const uint8_t *data, size_t len, uint16_t *vaa_name)
{
    const uint8_t *p, *end;
    size_t offset = 0;

    *vaa_name = 0;
    if (len < DLMS_LLC_LEN + 10) return -1;

    if (data[0] == 0xE6 && data[1] == 0xE7 && data[2] == 0x00)
        offset = DLMS_LLC_LEN;

    p = data + offset;
    end = data + len;

    /* Scan for BE tag (user-information) */
    while (p + 4 < end) {
        if (*p == 0xBE) {
            p++;  /* skip BE */
            if (p >= end) return -1;
            p++;  /* skip BE length */
            if (p >= end || *p != 0x04) return -1;  /* OCTET STRING tag */
            p++;
            if (p >= end) return -1;
            {
                uint8_t os_len = *p++;
                if (p + os_len > end || os_len < 2) return -1;
                /* VAA name is the last 2 bytes of InitiateResponse */
                *vaa_name = (uint16_t)((p[os_len - 2] << 8) | p[os_len - 1]);
            }
            log_msg("AARE VAA name: 0x%04X", *vaa_name);
            return 0;
        }
        p++;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* Association SN object_list parser                                     */
/* ------------------------------------------------------------------ */

int dlms_parse_object_list(const uint8_t *data, size_t len,
                           dlms_obj_list_t *list)
{
    const uint8_t *p, *end;
    size_t offset = 0, arr_count;
    int i;

    list->count = 0;
    if (len < DLMS_LLC_LEN + 4) return -1;

    if (data[0] == 0xE6 && data[1] == 0xE7 && data[2] == 0x00)
        offset = DLMS_LLC_LEN;

    p = data + offset;
    end = data + len;

    /* ReadResponse tag + count */
    if (p >= end || *p != DLMS_TAG_READ_RSP) return -1;
    p++;
    if (p >= end) return -1;
    p++;  /* item count (expect 1) */

    /* data-access-result: 0x00 = data */
    if (p >= end || *p != 0x00) return -1;
    p++;

    /* Outer array tag */
    if (p >= end || *p != 0x01) return -1;
    p++;

    /* Array count (BER) */
    if (ber_decode_length(&p, end, &arr_count) < 0) return -1;

    log_verbose("Object list: %zu entries", arr_count);

    for (i = 0; i < (int)arr_count && i < DLMS_MAX_OBJECTS && p < end; i++) {
        int16_t base_name;
        uint16_t class_id;
        uint8_t elem_count;

        /* structure tag + element count */
        if (p >= end || *p != 0x02) break; p++;
        if (p >= end) break;
        elem_count = *p++;

        /* base_name: int16 (tag 0x10) */
        if (p >= end || *p != 0x10) break; p++;
        if (p + 2 > end) break;
        base_name = (int16_t)((p[0] << 8) | p[1]);
        p += 2;

        /* class_id: uint16 (tag 0x12) */
        if (p >= end || *p != 0x12) break; p++;
        if (p + 2 > end) break;
        class_id = (uint16_t)((p[0] << 8) | p[1]);
        p += 2;

        /* version: uint8 (tag 0x11) */
        if (p >= end || *p != 0x11) break; p++;
        if (p >= end) break;
        p++;  /* skip version value */

        /* logical_name: octet-string(6) (tag 0x09, len 0x06) */
        if (p >= end || *p != 0x09) break; p++;
        if (p >= end || *p != 0x06) break; p++;
        if (p + 6 > end) break;

        list->obj[list->count].base_sn  = (uint16_t)base_name;
        list->obj[list->count].class_id = class_id;
        memcpy(list->obj[list->count].obis, p, 6);
        list->count++;
        p += 6;

        /* Skip access_rights if present (5th element onwards) */
        if (elem_count > 4) {
            int ei;
            for (ei = 4; ei < elem_count; ei++) {
                if (dlms_skip_element(&p, end) < 0) goto obj_done;
            }
        }
    }
obj_done:

    log_msg("Object list: %d objects parsed", list->count);
    return list->count;
}

/* ------------------------------------------------------------------ */
/* Object SN lookup                                                     */
/* ------------------------------------------------------------------ */

int dlms_find_object_sn(const dlms_obj_list_t *list, uint16_t class_id,
                        const uint8_t obis[6], uint16_t *base_sn)
{
    int i;
    for (i = 0; i < list->count; i++) {
        if (list->obj[i].class_id == class_id &&
            memcmp(list->obj[i].obis, obis, 6) == 0) {
            *base_sn = list->obj[i].base_sn;
            return 0;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* Scaler/unit parser                                                   */
/* ------------------------------------------------------------------ */

int dlms_parse_scaler_units(const uint8_t *data, size_t len,
                            lp_capture_def_t *cap,
                            const int *col_indices, int num_cols)
{
    const uint8_t *p, *end;
    size_t offset = 0;
    uint8_t count;
    int item;

    if (len < DLMS_LLC_LEN + 4 || num_cols <= 0) return -1;

    if (data[0] == 0xE6 && data[1] == 0xE7 && data[2] == 0x00)
        offset = DLMS_LLC_LEN;

    p = data + offset;
    end = data + len;

    /* ReadResponse tag + count */
    if (p >= end || *p != DLMS_TAG_READ_RSP) return -1;
    p++;
    if (p >= end) return -1;
    count = *p++;

    for (item = 0; item < count && item < num_cols && p < end; item++) {
        uint8_t choice = *p++;
        if (choice == 0x00) {
            /* data (success) — expect struct(2) { int8, enum } */
            if (p >= end || *p != 0x02) { p++; continue; } p++;
            if (p >= end || *p != 0x02) { p++; continue; } p++;

            /* scaler: int8 (tag 0x0F) */
            if (p >= end || *p != 0x0F) continue; p++;
            if (p >= end) return -1;
            {
                int8_t scaler = (int8_t)*p++;

                /* unit: enum (tag 0x16) */
                if (p >= end || *p != 0x16) continue; p++;
                if (p >= end) return -1;
                {
                    uint8_t unit = *p++;
                    int ci = col_indices[item];
                    if (ci >= 0 && ci < cap->count) {
                        cap->obj[ci].scaler = scaler;
                        cap->obj[ci].unit   = unit;
                        log_verbose("  col %d: scaler=%d unit=%d", ci, scaler, unit);
                    }
                }
            }
        } else if (choice == 0x01) {
            /* data-access-result (error) — skip 1 byte */
            if (p < end) p++;
        } else {
            break;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Column map file loader                                               */
/* ------------------------------------------------------------------ */

int dlms_load_column_map(const char *filepath, const char *meter_type,
                         int lp_profile, lp_col_map_t *map)
{
    FILE *f;
    char line[256];
    char section_header[32];
    int  in_section = 0;

    map->count = 0;

    f = fopen(filepath, "r");
    if (!f) {
        log_msg("Cannot open column map file: %s", filepath);
        return -1;
    }

    snprintf(section_header, sizeof(section_header), "[%s_LP%d]",
             meter_type, lp_profile);

    while (fgets(line, sizeof(line), f) != NULL) {
        char *p = line;

        /* Skip leading whitespace */
        while (*p == ' ' || *p == '\t') p++;

        /* Skip comments and empty lines */
        if (*p == '#' || *p == '\n' || *p == '\r' || *p == '\0')
            continue;

        /* Check for section header */
        if (*p == '[') {
            char *end = p + strlen(p) - 1;
            while (end > p && (*end == '\n' || *end == '\r' || *end == ' '))
                *end-- = '\0';
            in_section = (strcmp(p, section_header) == 0);
            continue;
        }

        if (!in_section)
            continue;

        /* Parse: col_index,multiplier,dp[,suffix] */
        if (map->count >= LP_COL_MAP_MAX)
            break;

        {
            lp_col_map_entry_t *e = &map->entries[map->count];
            int col, dp, ci;
            double mult;
            char *c;

            if (sscanf(p, "%d,%lf,%d", &col, &mult, &dp) < 3)
                continue;

            e->col_index   = col;
            e->multiplier  = mult;
            e->dp          = dp;
            e->suffix[0]   = '\0';

            /* Find suffix after 3rd comma */
            c = p;
            for (ci = 0; ci < 3 && c; ci++) {
                c = strchr(c, ',');
                if (c) c++;
            }
            if (c && *c && *c != '\r' && *c != '\n') {
                int si = 0;
                while (*c && *c != '\r' && *c != '\n' && si < 15)
                    e->suffix[si++] = *c++;
                e->suffix[si] = '\0';
                /* Trim trailing spaces */
                while (si > 0 && e->suffix[si - 1] == ' ')
                    e->suffix[--si] = '\0';
            }

            log_verbose("  col %d: mult=%.6f dp=%d suffix=\"%s\"",
                        e->col_index, e->multiplier, e->dp, e->suffix);
            map->count++;
        }
    }

    fclose(f);
    log_msg("Column map: loaded %d entries for %s", map->count, section_header);
    return map->count;
}

/* ------------------------------------------------------------------ */
/* CLI datetime parser                                                  */
/* ------------------------------------------------------------------ */

int dlms_parse_datetime_str(const char *str, dlms_datetime_t *dt)
{
    int year, month, day, hour, minute, second;

    if (sscanf(str, "%d-%d-%dT%d:%d:%d",
               &year, &month, &day, &hour, &minute, &second) != 6) {
        return -1;
    }

    if (year < 2000 || year > 2099 || month < 1 || month > 12 ||
        day < 1 || day > 31 || hour < 0 || hour > 23 ||
        minute < 0 || minute > 59 || second < 0 || second > 59) {
        return -1;
    }

    dt->year   = (uint16_t)year;
    dt->month  = (uint8_t)month;
    dt->day    = (uint8_t)day;
    dt->hour   = (uint8_t)hour;
    dt->minute = (uint8_t)minute;
    dt->second = (uint8_t)second;

    return 0;
}

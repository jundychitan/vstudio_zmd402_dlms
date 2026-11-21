/*
 * meter_read.c — Full meter register snapshot (MAP110-compatible).
 *
 * Reads every object discovered in the association object list,
 * classifies by OBIS group, and formats a MAP110-style report.
 */

#include "meter_read.h"
#include "util.h"

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>

/* ------------------------------------------------------------------ */
/* Placeholder OBIS — objects with this code have no real register     */
/* ------------------------------------------------------------------ */

static const uint8_t OBIS_PLACEHOLDER[6] = { 0, 0, 0x7F, 0, 0, 0 };

/* ------------------------------------------------------------------ */
/* meter_read_init                                                      */
/* ------------------------------------------------------------------ */

/*
 * Only these DLMS class IDs have simple readable value attributes.
 * Other classes (ProfileGeneric=7, AssociationSN=12, ScriptTable=9,
 * IEC/HDLC setup, etc.) return complex arrays/structures that would
 * overwhelm the parser and desynchronize HDLC.
 */
static int is_readable_class (uint16_t class_id)
{
	switch (class_id) {
		case 1:  /* Data         — attr 2 = value (any simple type) */
		case 3:  /* Register     — attr 2 = value (scalar) */
		case 4:  /* ExtendedReg  — attr 2 = value (scalar) */
		case 5:  /* DemandReg    — attr 2 = current_average (struct/scalar) */
		case 8:  /* Clock        — attr 2 = datetime (octet-string 12) */
			return 1;
		default:
			return 0;
	}
}

int meter_read_init (meter_read_t *mr, const dlms_obj_list_t *list)
{
	int i, n = 0, skipped_class = 0;

	memset (mr, 0, sizeof (*mr));

	for (i = 0; i < list->count && n < DLMS_MAX_OBJECTS; i++) {
		/* Skip placeholder OBIS (0.0.127.0.0.0) */
		if (memcmp (list->obj[i].obis, OBIS_PLACEHOLDER, 6) == 0)
			continue;

		/* Skip non-register classes (ProfileGeneric, Association, etc.) */
		if (!is_readable_class (list->obj[i].class_id)) {
			skipped_class++;
			continue;
		}

		memcpy (mr->reg[n].obis, list->obj[i].obis, 6);
		mr->reg[n].class_id = list->obj[i].class_id;
		mr->reg[n].base_sn  = list->obj[i].base_sn;
		n++;
	}

	mr->count = n;
	log_msg ("Meter read: %d registers (from %d objects, %d placeholders, %d non-register skipped)",
	         n, list->count, list->count - n - skipped_class, skipped_class);
	return n;
}

/* ------------------------------------------------------------------ */
/* OBIS group classification                                            */
/* ------------------------------------------------------------------ */

meter_group_t meter_obis_group (const uint8_t obis[6])
{
	uint8_t A = obis[0], B = obis[1], C = obis[2], D = obis[3], E = obis[4];

	/* Clock (class 8, 0.0.1.0.0.255) */
	if (A == 0 && B == 0 && C == 1 && D == 0 && E == 0)
		return GRP_CLOCK;

	/* 0-0:42.0.0 COSEM logical device name */
	if (A == 0 && B == 0 && C == 42)
		return GRP_IDENT;

	/* 0-0:97.97.0 Error code */
	if (C == 97 && D == 97)
		return GRP_DIAGNOSTICS;

	/* Communication: 0-x:22.0.0 HDLC addresses */
	if (C == 22 && D == 0)
		return GRP_COMMUNICATION;

	/* 0-0:96.xx — large family, split by D */
	if (C == 96) {
		if (D == 1)   return GRP_IDENT;         /* identification numbers */
		if (D == 2)   return GRP_DIAGNOSTICS;    /* parameterisation dates */
		if (D == 3)   return GRP_DIAGNOSTICS;    /* control signal states */
		if (D == 4)   return GRP_DIAGNOSTICS;    /* internal control */
		if (D == 5)   return GRP_DIAGNOSTICS;    /* internal operating status */
		if (D == 6)   return GRP_DIAGNOSTICS;    /* battery */
		if (D == 7)   return GRP_POWER_QUALITY;  /* power failures */
		if (D == 8)   return GRP_DIAGNOSTICS;    /* operating time */
		if (D == 90) {
			if (E == 1 || E == 2) return GRP_COMMUNICATION;
			return GRP_IDENT;                    /* 96.90.0 = config ID */
		}
		if (D == 99)  return GRP_IDENT;          /* display list ID */
		if (D == 240) {
			if (E == 12) return GRP_CONSTANTS;   /* event number */
			if (E == 8 || E == 9) return GRP_CONSTANTS; /* HW ID */
			return GRP_CONSTANTS;
		}
		return GRP_DIAGNOSTICS;  /* fallback for other 96.x */
	}

	/* Identification / firmware / constants: C=0 */
	if (C == 0) {
		if (D <= 0)  return GRP_IDENT;           /* 0.0.x identification */
		if (D == 1)  return GRP_DIAGNOSTICS;     /* billing reset counter/date */
		if (D == 2)  return GRP_IDENT;           /* firmware identifiers */
		if (D == 3)  return GRP_CONSTANTS;       /* LED constants */
		if (D == 4)  return GRP_CONSTANTS;       /* reading factors, CT/VT ratios */
		return GRP_IDENT;
	}

	/* Active TOU ID: 0-0:13.0.0 */
	if (A == 0 && B == 0 && C == 13 && D == 0)
		return GRP_IDENT;

	/* Losses: C=83, D=8 */
	if (C == 83 && D == 8)
		return GRP_LOSSES;

	/* Energy registers: D=8 */
	if (D == 8 && C != 83) {
		if (E == 0 && B == 1)  return GRP_ENERGY_TOTAL;
		if (E == 1)            return GRP_ENERGY_RATED;
		if (B == 0 && E == 128) return GRP_ENERGY_RATED;  /* harmonic energy */
		return GRP_ENERGY_TOTAL;
	}

	/* Demand: D=5 (last average), D=6 (max demand) */
	if (D == 5 && C != 96) {
		/* 1-1:13.5.0 = last average PF → Power Quality in MAP110 */
		if (C == 13) return GRP_POWER_QUALITY;
		return GRP_DEMAND;
	}
	if (D == 6) return GRP_DEMAND;

	/* Cumulative max demand: D=2, C=1..4 */
	if (D == 2 && C >= 1 && C <= 4)
		return GRP_DEMAND;

	/* Instantaneous: D=7 */
	if (D == 7) {
		if (B == 0 && E == 128) return GRP_HARMONICS;  /* TTHD */
		if (B == 4)             return GRP_POWER_QUALITY; /* primary / ch4 */
		return GRP_POWER_QUALITY;
	}

	/* Billing period average PF: 1-1:13.0.0 */
	if (C == 13 && D == 0 && B == 1)
		return GRP_POWER_QUALITY;

	/* Profile Generic, SAP, etc. — skip in report */
	if (C == 99 || C == 98)
		return GRP_UNKNOWN;

	/* Extended register classes for energy with D=8 already handled */
	/* DemandRegister D=4 (current average) */
	if (D == 4)
		return GRP_DEMAND;

	/* Fallback: registers under A=1 B=1 with D=9 (apparent) */
	if (D == 9)
		return GRP_ENERGY_TOTAL;

	return GRP_UNKNOWN;
}

/* ------------------------------------------------------------------ */
/* Group name strings                                                   */
/* ------------------------------------------------------------------ */

static const char *s_group_names[GRP_COUNT] = {
	"Identification Numbers",
	"Clock",
	"Energy Total",
	"Energy (Rated)",
	"Demand",
	"Power Quality",
	"Total Harmonics",
	"Losses",
	"Diagnostics",
	"Communication",
	"Constants",
	""   /* GRP_UNKNOWN */
};

const char *meter_group_name (meter_group_t grp)
{
	if (grp >= 0 && grp < GRP_COUNT) return s_group_names[grp];
	return "";
}

/* ------------------------------------------------------------------ */
/* OBIS designation lookup                                              */
/* ------------------------------------------------------------------ */

typedef struct { uint8_t obis[6]; const char *name; } obis_name_t;

static const obis_name_t s_designations[] = {
	/* Identification */
	{{ 0,0,42,0,0,0xFF },   "COSEM logical device name" },
	{{ 0,0,96,1,0,0xFF },   "Identification number 2.1" },
	{{ 0,0,96,1,1,0xFF },   "Identification number 2.2" },
	{{ 1,0,0,2,0,0xFF },    "Active firmware identifier" },
	{{ 1,0,0,2,1,0xFF },    "Parameterisation ID" },
	{{ 1,0,0,2,4,0xFF },    "Connection ID" },
	{{ 1,0,0,2,7,0xFF },    "Passive calendar name" },
	{{ 1,0,0,2,8,0xFF },    "Active firmware signature" },

	/* Clock */
	{{ 0,0,1,0,0,0xFF },    "Clock" },

	/* Energy Total */
	{{ 1,1,1,8,0,0xFF },    "Active energy import +A (QI+QIV)" },
	{{ 1,1,2,8,0,0xFF },    "Active energy export -A (QII+QIII)" },
	{{ 1,1,3,8,0,0xFF },    "Reactive energy import +R (QI+QII)" },
	{{ 1,1,4,8,0,0xFF },    "Reactive energy export -R (QIII+QIV)" },
	{{ 1,1,9,8,0,0xFF },    "Apparent energy import +VA (QI+QIV)" },
	{{ 1,1,15,8,0,0xFF },   "Active energy A (QI+QII+QIII+QIV)" },
	{{ 1,1,17,8,0,0xFF },   "Energy active QI" },
	{{ 1,1,130,8,0,0xFF },  "Reactive energy (+R)+(-R)" },

	/* Energy Rated */
	{{ 1,0,1,8,128,0xFF },  "Total harmonic energy import" },
	{{ 1,0,2,8,128,0xFF },  "Total harmonic energy export" },
	{{ 1,1,1,8,1,0xFF },    "Gross Active energy import +A rate 1" },
	{{ 1,1,2,8,1,0xFF },    "Gross Active energy export -A rate 1" },
	{{ 1,1,3,8,1,0xFF },    "Reactive energy import +R rate 1" },
	{{ 1,1,4,8,1,0xFF },    "Reactive energy export -R rate 1" },

	/* Demand */
	{{ 1,1,1,5,0,0xFF },    "Last average demand +A (QI+QIV)" },
	{{ 1,1,2,5,0,0xFF },    "Last average demand -A (QII+QIII)" },
	{{ 1,1,3,5,0,0xFF },    "Last average demand +R (QI+QII)" },
	{{ 1,1,4,5,0,0xFF },    "Last average demand -R (QIII+QIV)" },
	{{ 1,1,9,5,0,0xFF },    "Last average demand +VA (QI+QIV)" },
	{{ 1,1,15,5,0,0xFF },   "Last average demand A" },
	{{ 1,1,17,5,0,0xFF },   "Last average demand active QI" },
	{{ 1,1,130,5,0,0xFF },  "Last average demand reactive (+R)+(-R)" },
	{{ 1,1,1,6,0,0xFF },    "Maximum demand +A (QI+QIV)" },
	{{ 1,1,2,6,0,0xFF },    "Maximum demand -A (QII+QIII)" },
	{{ 1,1,3,6,0,0xFF },    "Maximum demand +R (QI+QII)" },
	{{ 1,1,4,6,0,0xFF },    "Maximum demand -R (QIII+QIV)" },
	{{ 1,1,1,2,0,0xFF },    "Cumulative maximum demand +A (QI+QIV)" },
	{{ 1,1,2,2,0,0xFF },    "Cumulative maximum demand -A" },
	{{ 1,1,3,2,0,0xFF },    "Cumulative maximum demand +R" },
	{{ 1,1,4,2,0,0xFF },    "Cumulative maximum demand -R" },

	/* Power Quality — instantaneous */
	{{ 1,1,13,7,0,0xFF },   "Total power factor" },
	{{ 1,1,14,7,0,0xFF },   "Mains frequency" },
	{{ 1,1,32,7,0,0xFF },   "Voltage L1" },
	{{ 1,1,52,7,0,0xFF },   "Voltage L2" },
	{{ 1,1,72,7,0,0xFF },   "Voltage L3" },
	{{ 1,1,31,7,0,0xFF },   "Current L1" },
	{{ 1,1,51,7,0,0xFF },   "Current L2" },
	{{ 1,1,71,7,0,0xFF },   "Current L3" },
	{{ 1,1,91,7,0,0xFF },   "Neutral current" },
	{{ 1,1,33,7,0,0xFF },   "Power factor L1" },
	{{ 1,1,53,7,0,0xFF },   "Power factor L2" },
	{{ 1,1,73,7,0,0xFF },   "Power factor L3" },
	{{ 1,1,81,7,0,0xFF },   "Angle U(L1) to U(L1)" },
	{{ 1,1,81,7,1,0xFF },   "Angle U(L2) to U(L1)" },
	{{ 1,1,81,7,2,0xFF },   "Angle U(L3) to U(L1)" },
	{{ 1,1,81,7,4,0xFF },   "Angle I(L1) to U(L1)" },
	{{ 1,1,81,7,5,0xFF },   "Angle I(L2) to U(L1)" },
	{{ 1,1,81,7,6,0xFF },   "Angle I(L3) to U(L1)" },
	{{ 1,1,21,7,0,0xFF },   "Active power +P L1" },
	{{ 1,1,41,7,0,0xFF },   "Active power +P L2" },
	{{ 1,1,61,7,0,0xFF },   "Active power +P L3" },
	{{ 1,1,13,5,0,0xFF },   "Last average power factor" },
	{{ 1,1,13,0,0,0xFF },   "Billing period average power factor" },

	/* Power Quality — primary / channel 4 */
	{{ 1,4,9,7,0,0xFF },    "Apparent power import +S channel 4" },
	{{ 1,4,16,7,0,0xFF },   "Primary active power all phases" },
	{{ 1,4,29,7,0,0xFF },   "Apparent power import +S L1 channel 4" },
	{{ 1,4,32,7,0,0xFF },   "Primary voltage L1" },
	{{ 1,4,31,7,0,0xFF },   "Primary current L1" },
	{{ 1,4,36,7,0,0xFF },   "Primary active power L1" },
	{{ 1,4,49,7,0,0xFF },   "Apparent power import +S L2 channel 4" },
	{{ 1,4,52,7,0,0xFF },   "Primary voltage L2" },
	{{ 1,4,51,7,0,0xFF },   "Primary current L2" },
	{{ 1,4,56,7,0,0xFF },   "Primary active power L2" },
	{{ 1,4,69,7,0,0xFF },   "Apparent power import +S L3 channel 4" },
	{{ 1,4,72,7,0,0xFF },   "Primary voltage L3" },
	{{ 1,4,71,7,0,0xFF },   "Primary current L3" },
	{{ 1,4,76,7,0,0xFF },   "Primary active power L3" },
	{{ 1,4,91,7,0,0xFF },   "Primary neutral current" },
	{{ 1,4,131,7,0,0xFF },  "Primary reactive power all phases" },
	{{ 1,4,151,7,0,0xFF },  "Primary reactive power L1" },
	{{ 1,4,171,7,0,0xFF },  "Primary reactive power L2" },
	{{ 1,4,191,7,0,0xFF },  "Primary reactive power L3" },

	/* Power failures */
	{{ 0,0,96,7,0,0xFF },   "Number of power failures in all phases" },
	{{ 0,0,96,7,1,0xFF },   "Number of power failures L1" },
	{{ 0,0,96,7,2,0xFF },   "Number of power failures L2" },
	{{ 0,0,96,7,3,0xFF },   "Number of power failures L3" },

	/* Total Harmonics */
	{{ 1,0,11,7,128,0xFF }, "Relative TTHD current" },
	{{ 1,0,12,7,128,0xFF }, "Relative TTHD voltage" },
	{{ 1,0,15,7,128,0xFF }, "Relative TTHD active power" },
	{{ 1,0,31,7,128,0xFF }, "Relative TTHD current L1" },
	{{ 1,0,32,7,128,0xFF }, "Relative TTHD voltage L1" },
	{{ 1,0,51,7,128,0xFF }, "Relative TTHD current L2" },
	{{ 1,0,52,7,128,0xFF }, "Relative TTHD voltage L2" },
	{{ 1,0,71,7,128,0xFF }, "Relative TTHD current L3" },
	{{ 1,0,72,7,128,0xFF }, "Relative TTHD voltage L3" },

	/* Losses */
	{{ 1,1,83,8,3,0xFF },   "Active line losses (OLA)" },
	{{ 1,1,83,8,6,0xFF },   "Active transformer losses (NLA)" },
	{{ 1,1,83,8,19,0xFF },  "Total transformer losses U^2 (Fe)" },
	{{ 1,1,83,8,20,0xFF },  "Total line losses I^2 (Cu)" },

	/* Diagnostics */
	{{ 0,0,97,97,0,0xFF },  "Error code" },
	{{ 0,0,96,2,0,0xFF },   "Number of parameterisations" },
	{{ 0,0,96,2,1,0xFF },   "Date of last parameterisation" },
	{{ 0,0,96,2,2,0xFF },   "Activation date of active calendar (TOU)" },
	{{ 0,0,96,2,7,0xFF },   "Activation date of passive calendar (TOU)" },
	{{ 0,0,96,3,1,0xFF },   "State of input control signals" },
	{{ 0,0,96,3,2,0xFF },   "State of output control signals" },
	{{ 0,0,96,4,0,0xFF },   "State of internal control signals" },
	{{ 0,0,96,5,0,0xFF },   "Internal operating status" },
	{{ 0,0,96,6,0,0xFF },   "Battery use time" },
	{{ 0,0,96,6,3,0xFF },   "Battery voltage" },
	{{ 0,0,96,8,0,0xFF },   "Operating time" },
	{{ 1,0,0,1,0,0xFF },    "Billing period reset counter" },
	{{ 1,0,0,1,2,0xFF },    "Date of last billing period reset" },
	{{ 0,1,96,3,4,0xFF },   "State of I/O control signals channel 1" },
	{{ 0,1,96,2,5,0xFF },   "Date of last calibration" },

	/* Communication */
	{{ 0,0,22,0,0,0xFF },   "HDLC device address" },
	{{ 0,1,22,0,0,0xFF },   "HDLC device address channel 1" },
	{{ 0,0,96,90,1,0xFF },  "IEC device address" },
	{{ 0,0,96,90,2,0xFF },  "HDLC lower MAC address" },

	/* Constants */
	{{ 1,0,0,3,6,0xFF },    "LED ampere squared hours" },
	{{ 1,0,0,3,7,0xFF },    "LED voltage squared hours" },
	{{ 1,1,0,3,0,0xFF },    "LED active energy" },
	{{ 1,1,0,3,1,0xFF },    "LED reactive energy" },
	{{ 1,1,0,4,0,0xFF },    "Demand reading factor" },
	{{ 1,1,0,4,1,0xFF },    "Energy reading factor" },
	{{ 1,1,0,4,2,0xFF },    "Current transformer ratio" },
	{{ 1,1,0,4,3,0xFF },    "Voltage transformer ratio" },
	{{ 0,0,96,240,12,0xFF },"Event number" },
};
#define NUM_DESIGNATIONS  (sizeof(s_designations) / sizeof(s_designations[0]))

const char *meter_obis_designation (const uint8_t obis[6])
{
	static char buf[48];
	size_t i;

	for (i = 0; i < NUM_DESIGNATIONS; i++) {
		if (memcmp (s_designations[i].obis, obis, 5) == 0) /* match A-B:C.D.E */
			return s_designations[i].name;
	}

	/* Fallback: formatted OBIS string */
	snprintf (buf, sizeof (buf), "%d.%d.%d.%d.%d.%d",
	          obis[0], obis[1], obis[2], obis[3], obis[4], obis[5]);
	return buf;
}

/* ------------------------------------------------------------------ */
/* DLMS unit enum → suffix string                                       */
/* ------------------------------------------------------------------ */

static const char *dlms_unit_str (uint8_t unit)
{
	switch (unit) {
		case 27: return "kW";
		case 28: return "kVA";
		case 29: return "kvar";
		case 30: return "kWh";
		case 31: return "kVAh";
		case 32: return "kvarh";
		case 33: return "A";
		case 35: return "V";
		case 44: return "Hz";
		case 255: return "";
		default: return "";
	}
}

/* ------------------------------------------------------------------ */
/* meter_read_parse_batch                                               */
/* ------------------------------------------------------------------ */

int meter_read_parse_batch (const uint8_t *data, size_t len,
                            meter_reg_t *regs, const int *indices,
                            int count, int is_scaler)
{
	const uint8_t *p, *end;
	size_t offset = 0;
	uint8_t rsp_count;
	int item, parsed = 0;

	if (len < 6) return -1;

	/* Skip LLC header */
	if (data[0] == 0xE6 && data[1] == 0xE7 && data[2] == 0x00)
		offset = 3;

	p = data + offset;
	end = data + len;

	/* ReadResponse tag + count */
	if (p >= end || *p != DLMS_TAG_READ_RSP) return -1;
	p++;
	if (p >= end) return -1;
	rsp_count = *p++;

	for (item = 0; item < rsp_count && item < count && p < end; item++) {
		int ri = indices[item];  /* register index */
		uint8_t choice = *p++;

		if (choice == 0x00) {
			/* data (success) */
			if (is_scaler) {
				/* Expect struct(2) { int8 scaler, enum unit } */
				if (p + 5 > end) break;
				if (p[0] != 0x02 || p[1] != 0x02) { p += 5; parsed++; continue; }
				p += 2;
				if (*p != 0x0F) { parsed++; continue; } p++;
				regs[ri].scaler = (int8_t)*p++;
				if (*p != 0x16) { parsed++; continue; } p++;
				regs[ri].unit = *p++;
				regs[ri].has_scaler = 1;
			} else {
				/* Parse value by type tag */
				uint8_t tag;
				if (p >= end) break;
				tag = *p++;
				regs[ri].value_tag = tag;

				switch (tag) {
					case 0x09: case 0x0A: { /* octet-string / visible-string */
						size_t slen;
						if (p >= end) goto done;
						/* BER length decoding (handles lengths > 127) */
						if (*p <= 0x7F) {
							slen = *p++;
						} else if (*p == 0x81 && p + 1 < end) {
							p++;
							slen = *p++;
						} else if (*p == 0x82 && p + 2 < end) {
							p++;
							slen = (size_t)((p[0] << 8) | p[1]);
							p += 2;
						} else {
							goto done;
						}
						if (p + slen > end) goto done;
						if (slen <= METER_REG_STR_MAX) {
							memcpy (regs[ri].str_buf, p, slen);
							regs[ri].str_len = (int)slen;
						}
						p += slen;
						regs[ri].has_value = 1;
						break;
					}
					case 0x05: { /* int32 */
						if (p + 4 > end) goto done;
						regs[ri].raw_value = (int32_t)((p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3]);
						p += 4;
						regs[ri].has_value = 1;
						break;
					}
					case 0x06: { /* uint32 */
						if (p + 4 > end) goto done;
						regs[ri].raw_value = (int64_t)(uint32_t)((p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3]);
						p += 4;
						regs[ri].has_value = 1;
						break;
					}
					case 0x12: { /* uint16 */
						if (p + 2 > end) goto done;
						regs[ri].raw_value = (uint16_t)((p[0]<<8)|p[1]);
						p += 2;
						regs[ri].has_value = 1;
						break;
					}
					case 0x10: { /* int16 */
						if (p + 2 > end) goto done;
						regs[ri].raw_value = (int16_t)((p[0]<<8)|p[1]);
						p += 2;
						regs[ri].has_value = 1;
						break;
					}
					case 0x0F: { /* int8 */
						if (p + 1 > end) goto done;
						regs[ri].raw_value = (int8_t)*p++;
						regs[ri].has_value = 1;
						break;
					}
					case 0x11: { /* uint8 */
						if (p + 1 > end) goto done;
						regs[ri].raw_value = *p++;
						regs[ri].has_value = 1;
						break;
					}
					case 0x16: { /* enum */
						if (p + 1 > end) goto done;
						regs[ri].raw_value = *p++;
						regs[ri].has_value = 1;
						break;
					}
					case 0x14: { /* int64 */
						int bi;
						if (p + 8 > end) goto done;
						regs[ri].raw_value = 0;
						for (bi = 0; bi < 8; bi++)
							regs[ri].raw_value = (regs[ri].raw_value << 8) | p[bi];
						p += 8;
						regs[ri].has_value = 1;
						break;
					}
					case 0x15: { /* uint64 */
						int bi;
						if (p + 8 > end) goto done;
						regs[ri].raw_value = 0;
						for (bi = 0; bi < 8; bi++)
							regs[ri].raw_value = (regs[ri].raw_value << 8) | p[bi];
						p += 8;
						regs[ri].has_value = 1;
						break;
					}
					case 0x01: { /* array — skip complex types */
						/* Try to skip using simple BER length */
						if (p < end) {
							uint8_t al = *p++;
							/* just mark as no-value for now */
						}
						break;
					}
					case 0x02: { /* structure — e.g. max demand with timestamp */
						if (p >= end) goto done;
						uint8_t sc = *p++;
						/* For DemandRegister class 5, attr 2 returns struct:
						   first element is the numeric value */
						if (sc >= 1 && p < end) {
							uint8_t vtag = *p++;
							if (vtag == 0x06 && p + 4 <= end) {
								regs[ri].raw_value = (int64_t)(uint32_t)((p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3]);
								regs[ri].value_tag = vtag;
								p += 4;
								regs[ri].has_value = 1;
							} else if (vtag == 0x05 && p + 4 <= end) {
								regs[ri].raw_value = (int32_t)((p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3]);
								regs[ri].value_tag = vtag;
								p += 4;
								regs[ri].has_value = 1;
							}
							/* Skip remaining struct elements */
							/* (timestamp etc. — not stored for now) */
							int se;
							for (se = 1; se < sc && p < end; se++) {
								uint8_t st = *p++;
								switch (st) {
									case 0x09: { uint8_t sl = *p++; p += sl; break; }
									case 0x05: case 0x06: p += 4; break;
									case 0x12: case 0x10: p += 2; break;
									case 0x0F: case 0x11: case 0x16: p += 1; break;
									case 0x14: case 0x15: p += 8; break;
									default: goto done;
								}
							}
						}
						break;
					}
					default:
						/* Unknown type — skip this item */
						log_verbose ("  MR: unknown value tag 0x%02X for reg %d", tag, ri);
						goto done;
				}
			}
			parsed++;
		} else if (choice == 0x01) {
			/* data-access-result (error) — skip 1 byte */
			if (p < end) p++;
			parsed++;
		} else {
			log_verbose ("  MR: unexpected choice 0x%02X at item %d", choice, item);
			break;
		}
	}

done:
	return parsed;
}

/* ------------------------------------------------------------------ */
/* Format a single register value as a string                           */
/* ------------------------------------------------------------------ */

/* Check if an OBIS code is a power factor register */
static int is_power_factor_obis (const uint8_t obis[6])
{
	uint8_t C = obis[2], D = obis[3];
	/* PF OBIS codes: C=13 (total), C=33 (L1), C=53 (L2), C=73 (L3)
	   with D=7 (instantaneous), D=5 (last average), or D=0 (billing avg) */
	if (C == 13 || C == 33 || C == 53 || C == 73) {
		if (D == 7 || D == 5 || D == 0)
			return 1;
	}
	return 0;
}

/* Check if an OBIS code is a phase angle register */
static int is_phase_angle_obis (const uint8_t obis[6])
{
	return (obis[2] == 81 && obis[3] == 7);
}

static void format_value (const meter_reg_t *r, char *buf, size_t buflen,
                          char *unit_buf, size_t ubuflen)
{
	buf[0] = '\0';
	unit_buf[0] = '\0';

	if (!r->has_value) return;

	/* Octet-string / visible-string */
	if (r->value_tag == 0x09 || r->value_tag == 0x0A) {
		if (r->value_tag == 0x0A && r->str_len > 0) {
			/* Visible-string: print as text */
			int cpy = r->str_len < (int)buflen - 1 ? r->str_len : (int)buflen - 1;
			memcpy (buf, r->str_buf, cpy);
			buf[cpy] = '\0';
		} else if (r->value_tag == 0x09 && r->str_len == 12) {
			/* 12-byte DLMS datetime */
			dlms_datetime_t dt;
			dlms_decode_datetime (r->str_buf, &dt);
			snprintf (buf, buflen, "%04d-%02d-%02d %02d:%02d:%02d",
			          dt.year, dt.month, dt.day,
			          dt.hour, dt.minute, dt.second);
		} else if (r->str_len > 0) {
			/* Hex dump */
			int i;
			int maxb = r->str_len;
			if (maxb * 2 >= (int)buflen) maxb = ((int)buflen - 1) / 2;
			for (i = 0; i < maxb; i++)
				snprintf (buf + i * 2, buflen - i * 2, "%02X", r->str_buf[i]);
		}
		return;
	}

	/* Numeric value with scaler+unit */
	if (r->has_scaler && r->unit != 0) {
		double val = (double)r->raw_value * pow (10.0, (double)r->scaler);
		int dp = 0;
		const char *usuf = dlms_unit_str (r->unit);

		/* Determine decimal places by unit */
		switch (r->unit) {
			case 30: case 31: case 32:     /* Wh/VAh/varh → kWh etc */
				dp = 5; break;
			case 27: case 28: case 29:     /* W/VA/var → kW etc */
				dp = 3; break;
			case 33:                        /* A */
				dp = 2; break;
			case 35:                        /* V */
				dp = 1; break;
			case 44:                        /* Hz */
				dp = 2; break;
			case 255:                       /* unitless (PF etc) */
				dp = 3; break;
			default: dp = 3; break;
		}

		/* Energy units: divide by 1000 for kilo display when scaler allows */
		if (r->unit == 30 || r->unit == 31 || r->unit == 32) {
			val /= 1000.0;
		}
		if (r->unit == 27 || r->unit == 28 || r->unit == 29) {
			val /= 1000.0;
		}

		/* Power factor: if |value| > 1.0, meter returns invalid sentinel
		   (no current flowing). Display "-.--" like MAP110 does. */
		if (is_power_factor_obis (r->obis) && (val > 1.0 || val < -1.0)) {
			snprintf (buf, buflen, "-.--");
			unit_buf[0] = '\0';
		}
		/* Phase angles: if value > 360 or invalid, display "---.-" */
		else if (is_phase_angle_obis (r->obis) && (val > 360.0 || val < -360.0)) {
			snprintf (buf, buflen, "---.-");
			snprintf (unit_buf, ubuflen, "\xC2\xB0"); /* degree sign */
		}
		else {
			snprintf (buf, buflen, "%.*f", dp, val);
		}
		snprintf (unit_buf, ubuflen, "%s", usuf);
	} else {
		/* No scaler — raw integer */
		snprintf (buf, buflen, "%lld", (long long)r->raw_value);
	}
}

/* ------------------------------------------------------------------ */
/* Format OBIS code as string                                           */
/* ------------------------------------------------------------------ */

static void obis_str (const uint8_t o[6], char *buf, size_t buflen)
{
	snprintf (buf, buflen, "%d.%d.%d.%d.%d.%d", o[0], o[1], o[2], o[3], o[4], o[5]);
}

/* ------------------------------------------------------------------ */
/* meter_read_format                                                    */
/* ------------------------------------------------------------------ */

void meter_read_format (const meter_read_t *mr, FILE *out,
                        const char *meter_serial, const char *fw_type)
{
	int gi, ri;

	if (!out) return;

	/* CSV header — matches prometer100 data_output.c format */
	fprintf (out, "OBIS_Code,Description,Value,Unit\n");

	/* Iterate groups in MAP110 order */
	for (gi = 0; gi < GRP_COUNT; gi++) {
		meter_group_t grp = (meter_group_t)gi;

		if (grp == GRP_UNKNOWN) continue;

		for (ri = 0; ri < mr->count; ri++) {
			const meter_reg_t *r = &mr->reg[ri];
			char ostr[32], vbuf[128], ubuf[32];

			if (!r->has_value) continue;
			if (meter_obis_group (r->obis) != grp) continue;

			obis_str (r->obis, ostr, sizeof (ostr));
			format_value (r, vbuf, sizeof (vbuf), ubuf, sizeof (ubuf));

			fprintf (out, "%s,%s,%s,%s\n",
			         ostr,
			         meter_obis_designation (r->obis),
			         vbuf,
			         ubuf);
		}
	}

	fflush (out);
}

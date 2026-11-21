#ifndef METER_READ_H
#define METER_READ_H

#include "dlms.h"

/* Batch size for SN ReadRequests.
 * With meter max_info_recv=62 bytes and LLC(3)+tag(1)+count(1)=5 overhead,
 * each SN item is 3 bytes, so max = (62-5)/3 = 19 items per single frame.
 */
#define MR_BATCH_SIZE  19

/*
 * Initialize meter_read_t from the association object list.
 * Skips placeholder OBIS codes (0.0.127.0.0.0).
 * Returns number of registers populated.
 */
int meter_read_init (meter_read_t *mr, const dlms_obj_list_t *list);

/*
 * Classify an OBIS code into a MAP110 report group.
 */
meter_group_t meter_obis_group (const uint8_t obis[6]);

/*
 * Return MAP110 human-readable designation for an OBIS code.
 * Falls back to "A-B:C.D.E" format if not in the lookup table.
 * The returned pointer is to a static buffer — copy if needed.
 */
const char *meter_obis_designation (const uint8_t obis[6]);

/*
 * Return the group name string for a meter_group_t enum value.
 */
const char *meter_group_name (meter_group_t grp);

/*
 * Parse a ReadResponse batch into meter_reg_t entries.
 *
 * data/len:    raw reassembled response (including LLC).
 * regs:        the meter_read_t reg[] array.
 * indices:     which reg[] entries correspond to this batch.
 * count:       number of items in the batch.
 * is_scaler:   0 = parse as values, 1 = parse as scaler_unit structs.
 *
 * Returns number of items successfully parsed, or -1 on error.
 */
int meter_read_parse_batch (const uint8_t *data, size_t len,
                            meter_reg_t *regs, const int *indices,
                            int count, int is_scaler);

/*
 * Format and write the full meter-values report to a file.
 * Groups registers by MAP110 category, applies scaling.
 * serial/fw_type are printed in the header.
 */
void meter_read_format (const meter_read_t *mr, FILE *out,
                        const char *meter_serial, const char *fw_type);

/*
 * Compute the SN address for the value attribute (attr 2) of an object.
 * For all classes: base_sn + 0x08.
 */
static inline uint16_t mr_value_sn (uint16_t base_sn)
{
    return base_sn + 0x08;
}

/*
 * Compute the SN address for the scaler_unit attribute.
 * Class 3 (Register) / 4 (ExtendedRegister): attr 3 = base + 0x10
 * Class 5 (DemandRegister): attr 4 = base + 0x18
 * Returns 0 if the class doesn't have a scaler_unit attribute.
 */
static inline uint16_t mr_scaler_sn (uint16_t base_sn, uint16_t class_id)
{
    if (class_id == 3 || class_id == 4) return base_sn + 0x10;
    if (class_id == 5)                  return base_sn + 0x18;
    return 0;
}

#endif /* METER_READ_H */

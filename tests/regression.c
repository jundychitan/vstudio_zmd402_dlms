#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "runtime_config.h"
#include "output_paths.h"
#include "crc16.h"
#include "dlms.h"
#include "meter_read.h"
#include "util.h"

static void path(char *out, size_t size, const char *base, const char *name)
{
    int n = snprintf(out, size, "%s/%s", base, name);
    assert(n >= 0 && (size_t)n < size);
}

static void write_text(const char *name, const char *text)
{
    FILE *f = fopen(name, "w");
    assert(f);
    assert(fputs(text, f) >= 0);
    assert(fclose(f) == 0);
}

static void read_text(const char *name, char *out, size_t size)
{
    FILE *f = fopen(name, "r");
    assert(f);
    size_t n = fread(out, 1, size - 1, f);
    assert(!ferror(f));
    out[n] = '\0';
    fclose(f);
}

static void test_lp(const lp_col_map_t *map, int long64, const char *value)
{
    uint8_t data[128] = {0xE6,0xE7,0, 0x0C,1,0, 1,1, 2,3, 9,12};
    dlms_datetime_t timestamp = {2026,3,4,16,0,0};
    size_t n = 12 + dlms_encode_datetime(data + 12, &timestamp);
    data[n++] = 6;
    data[n++] = 0x80; data[n++] = 0x80; data[n++] = 0; data[n++] = 0;
    data[n++] = long64 ? 0x14 : 0x05;
    int width = long64 ? 8 : 4;
    for (int i = width - 1; i >= 0; i--)
        data[n++] = i >= 4 ? 0 : (uint8_t)(300u >> (i * 8));

    lp_capture_def_t capture = {0};
    capture.count = 3;
    const uint8_t clock_obis[] = {0,0,1,0,0,255};
    const uint8_t status_obis[] = {0,0,96,240,12,255};
    const uint8_t demand_obis[] = {1,1,1,4,0,255};
    memcpy(capture.obj[0].obis, clock_obis, 6);
    memcpy(capture.obj[1].obis, status_obis, 6);
    memcpy(capture.obj[2].obis, demand_obis, 6);
    capture.obj[0].class_id = 8;
    capture.obj[1].class_id = 1;
    capture.obj[2].class_id = 5;
    capture.obj[2].attr_idx = 3;
    FILE *f = tmpfile();
    assert(f);
    assert(dlms_parse_lp_data(data, n, f, &capture, map) == 1);
    rewind(f);
    char text[1024];
    size_t bytes = fread(text, 1, sizeof(text) - 1, f);
    text[bytes] = '\0';
    assert(strstr(text, "0-0:1.0.0,0-0:96.240.12 [hex],1-1:1.5.0 [kW]\n"));
    char expected[128];
    assert(snprintf(expected, sizeof(expected), "2026-03-04 16:00:00,80800000,%s\n", value) > 0);
    assert(strstr(text, expected));
    fclose(f);

    data[7] = 2;
    memcpy(data + n, data + 8, n - 8);
    f = tmpfile();
    assert(f);
    assert(dlms_parse_lp_data(data, n + n - 8, f, &capture, map) == 1);
    fclose(f);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    char directory[] = "/tmp/zmd402-tests-XXXXXX";
    char config[1024], missing[1024], original[1024], current[1024], working[1024];
    char map_path[1024], output[1024], text[4096], oversized[2048], small[4];
    const char *old_env = getenv("ZMD402_DLMS_CONFIG");
    char *saved_env = old_env ? strdup(old_env) : NULL;
    if (old_env) assert(saved_env);
    assert(getcwd(original, sizeof(original)));
    assert(mkdtemp(directory));
    path(config, sizeof(config), directory, "runtime.cfg");
    path(missing, sizeof(missing), directory, "missing.cfg");
    path(map_path, sizeof(map_path), argv[1], "lp_column_map.csv");
    write_text(config, "working_directory = \"/projects\";");
    assert(zmd402_dlms_runtime_load(config, 1, working, sizeof(working)) == 1);
    assert(!strcmp(working, "/projects"));
    write_text(config, "working_directory = \"/home/admin/projects///\";");
    assert(zmd402_dlms_runtime_load(config, 1, working, sizeof(working)) == 1);
    assert(!strcmp(working, "/home/admin/projects"));
    assert(zmd402_dlms_runtime_load(config, 1, small, sizeof(small)) == -1);
    const char *invalid[] = {
        "working_directory = ", "working_directory = 42;", "other = \"value\";",
        "working_directory = \"\";", "working_directory = \"relative\";"
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        write_text(config, invalid[i]);
        assert(zmd402_dlms_runtime_load(config, 1, working, sizeof(working)) == -1);
        assert(!strcmp(working, "/home/admin/projects"));
    }
    memset(oversized, 'x', sizeof(oversized) - 1);
    oversized[0] = '/';
    oversized[sizeof(oversized) - 1] = '\0';
    assert(snprintf(text, sizeof(text), "working_directory = \"%s\";", oversized) > 0);
    write_text(config, text);
    assert(zmd402_dlms_runtime_load(config, 1, working, sizeof(working)) == -1);
    assert(zmd402_dlms_runtime_load(missing, 0, working, sizeof(working)) == 0 && !working[0]);
    assert(zmd402_dlms_runtime_load(missing, 1, working, sizeof(working)) == -1);
    assert(zmd402_dlms_runtime_load("relative.cfg", 1, working, sizeof(working)) == -1);
    assert(setenv("ZMD402_DLMS_CONFIG", missing, 1) == 0);
    assert(zmd402_dlms_runtime_initialize() == -1);
    assert(snprintf(text, sizeof(text), "working_directory = \"%s/missing\";", directory) > 0);
    write_text(config, text);
    assert(setenv("ZMD402_DLMS_CONFIG", config, 1) == 0);
    assert(zmd402_dlms_runtime_initialize() == -1);
    assert(getcwd(current, sizeof(current)) && !strcmp(current, original));

    assert(crc16_ccitt((const uint8_t *)"123456789", 9) == 0x906E);
    uint8_t with_fcs[] = {'1','2','3','4','5','6','7','8','9',0x6E,0x90};
    assert(crc16_check(with_fcs, sizeof(with_fcs)));
    uint8_t pdu[DLMS_MAX_PDU], encoded[12];
    uint16_t sns[] = {SN_METER_SERIAL_1, SN_METER_SERIAL_2};
    const uint8_t expected_read[] = {0xE6,0xE6,0,5,2,2,0xFD,8,2,0xFF,8};
    assert(dlms_build_read_request(pdu, sns, 2) == sizeof(expected_read));
    assert(!memcmp(pdu, expected_read, sizeof(expected_read)));
    dlms_datetime_t start, end, decoded;
    assert(dlms_parse_datetime_str("2026-03-04T16:00:00", &start) == 0);
    assert(dlms_parse_datetime_str("2026-03-04T19:00:00", &end) == 0);
    assert(dlms_parse_datetime_str("not-a-date", &decoded) == -1);
    assert(dlms_encode_datetime(encoded, &start) == 12);
    dlms_decode_datetime(encoded, &decoded);
    assert(decoded.year == 2026 && decoded.month == 3 && decoded.day == 4 && decoded.hour == 16);
    assert(dlms_build_lp_request(pdu, SN_LP1_DATA, &start, &end) == 59);
    assert(pdu[6] == 0x62 && pdu[7] == 0x78 && !memcmp(pdu + 31, encoded, 12));
    assert(dlms_build_aarq(pdu) > 20 && pdu[0] == 0xE6 && pdu[3] == 0x60);

    lp_col_map_t b32, b40;
    assert(dlms_load_column_map(map_path, "B32", 1, &b32) == 6);
    assert(dlms_load_column_map(map_path, "B40", 1, &b40) == 8);
    assert(fabs(b32.entries[0].multiplier - 0.0001) < 1e-12 && b32.entries[0].dp == 4);
    assert(fabs(b40.entries[0].multiplier - 0.001) < 1e-12 && b40.entries[0].dp == 3);
    test_lp(&b32, 1, "0.0300");
    test_lp(&b40, 0, "0.300");

    assert(snprintf(text, sizeof(text), "working_directory = \"%s\";", directory) > 0);
    write_text(config, text);
    assert(zmd402_dlms_runtime_initialize() == 0);
    assert(getcwd(current, sizeof(current)) && !strcmp(current, directory));
    FILE *source = fopen(map_path, "r"), *copy = fopen("lp_column_map.csv", "w");
    assert(source && copy);
    size_t bytes;
    while ((bytes = fread(text, 1, sizeof(text), source)) > 0)
        assert(fwrite(text, 1, bytes, copy) == bytes);
    fclose(source);
    assert(fclose(copy) == 0);
    assert(dlms_load_column_map("lp_column_map.csv", "B32", 1, &b32) == 6);
    struct tm now = {0};
    now.tm_year = 126; now.tm_mon = 2; now.tm_mday = 4; now.tm_hour = 16;
    assert(zmd_report_path(output, sizeof(output), NULL, "out", "LGZ75159913", &now) == 0);
    assert(!strcmp(output, "out/75159913_2026-03-04_16-00-00.csv"));
    assert(zmd_lp_path(output, sizeof(output), NULL, "out", "LGZ75159913", 1, &end) == 0);
    assert(!strcmp(output, "out/75159913_lp1_2026-03-04.csv"));
    assert(zmd_lp_path(output, sizeof(output), "custom.csv", "ignored", "", 2, NULL) == 0);
    assert(!strcmp(output, "custom.csv"));
    assert(zmd_report_path(output, sizeof(output), "/tmp/absolute.csv", "ignored", "", NULL) == 0);
    assert(!strcmp(output, "/tmp/absolute.csv"));
    assert(zmd_report_path(output, sizeof(output), oversized, NULL, "", NULL) == -1);
    assert(zmd_lp_path(small, sizeof(small), NULL, "out", "LGZ75159913", 2, &end) == -1);
    assert(mkdir("out", 0700) == 0);
    assert(zmd_report_path(output, sizeof(output), NULL, "out", "LGZ75159913", &now) == 0);
    static meter_read_t reading;
    reading.count = 1;
    meter_reg_t *reg = &reading.reg[0];
    const uint8_t energy_obis[] = {1,1,1,8,0,255};
    memcpy(reg->obis, energy_obis, 6);
    reg->class_id = 3; reg->has_value = 1; reg->has_scaler = 1;
    reg->value_tag = 5; reg->raw_value = 1234500; reg->scaler = -3; reg->unit = 30;
    FILE *report = fopen(output, "w");
    assert(report);
    meter_read_format(&reading, report, "LGZ75159913", "B40");
    assert(fclose(report) == 0);
    read_text(output, text, sizeof(text));
    assert(strstr(text, "OBIS_Code,Description,Value,Unit\n"));
    assert(strstr(text, "1.1.1.8.0.255,") && strstr(text, "1.23450,kWh\n"));
    assert(unlink(output) == 0);
    assert(rmdir("out") == 0);

    log_buf_free();
    char label[256];
    memset(label, 'x', sizeof(label) - 1);
    label[sizeof(label) - 1] = '\0';
    uint8_t one_byte = 0xAB;
    g_verbose = 1;
    hex_dump(label, &one_byte, 1);
    g_verbose = 0;
    assert(log_flush_to_file("test.log") == 0);
    read_text("test.log", text, sizeof(text));
    assert(strlen(text) == 130 && !strcmp(text + 127, "AB\n"));
    assert(log_flush_to_file("missing/test.log") == -1);
    assert(bin_to_hex(NULL, 0, text, sizeof(text)) == 0 && text[0] == '\0');
    uint8_t binary[2];
    assert(hex_to_bin("01AB", binary, sizeof(binary)) == 2 && binary[1] == 0xAB);
    assert(bin_to_hex(binary, sizeof(binary), text, sizeof(text)) == 4 && !strcmp(text, "01AB"));
    log_buf_free();
    assert(unlink("test.log") == 0);
    assert(unlink("lp_column_map.csv") == 0);
    assert(chdir(original) == 0);
    assert(unlink(config) == 0);
    assert(rmdir(directory) == 0);
    if (saved_env) {
        assert(setenv("ZMD402_DLMS_CONFIG", saved_env, 1) == 0);
        free(saved_env);
    } else {
        assert(unsetenv("ZMD402_DLMS_CONFIG") == 0);
    }
    puts("ZMD402 runtime, CRC, PDU, B32/B40 scaling, report and logging tests passed");
    return 0;
}

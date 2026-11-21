/*
 * ZMD402 DLMS/COSEM Meter Reader
 * Communicates with Landis+Gyr ZMD402 meter via HDLC/DLMS.
 * Supports serial port (-p) or TCP/IP (-t) transport.
 * Replaces MAP110 software.
 */

#include "transport.h"
#include "serial.h"
#include "hdlc.h"
#include "dlms.h"
#include "meter_read.h"
#include "util.h"
#include "runtime_config.h"
#include "output_paths.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <getopt.h>
#include <ctype.h>
#include <time.h>

/* ------------------------------------------------------------------ */
/* Globals                                                              */
/* ------------------------------------------------------------------ */

static volatile sig_atomic_t g_quit = 0;
static hdlc_ctx_t g_ctx;          /* HDLC context (for SIGINT cleanup) */
static int g_connected = 0;       /* 1 after SNRM/UA succeeds */

/* ------------------------------------------------------------------ */
/* SIGINT handler — attempt clean disconnect                           */
/* ------------------------------------------------------------------ */

static void sigint_handler (int sig)
{
	(void)sig;
	g_quit = 1;
}

/* ------------------------------------------------------------------ */
/* Helper: send DLMS request and receive response                      */
/* ------------------------------------------------------------------ */

static int dlms_transact (hdlc_ctx_t *ctx, const uint8_t *pdu, size_t pdu_len)
{
	int rc;

	rc = hdlc_send_data (ctx, pdu, pdu_len);
	if (rc < 0) {
		log_msg ("Failed to send DLMS request");
		return -1;
	}

	rc = hdlc_recv_data (ctx);
	if (rc < 0) {
		log_msg ("Failed to receive DLMS response");
		return -1;
	}

	return rc;  /* total reassembled length */
}

/* ------------------------------------------------------------------ */
/* Usage                                                                */
/* ------------------------------------------------------------------ */

/* Default TCP port (matches prometer100) */
#define DEFAULT_TCP_PORT  4059

/*
 * Parse LP date range: "YYYY-MM-DD_HH:MM,YYYY-MM-DD_HH:MM"
 * (matches prometer100_dlms format — underscore separator, no seconds)
 * Returns 0 on success, -1 on error.
 */
static int parse_lp_range (const char *str, dlms_datetime_t *dt_start,
                           dlms_datetime_t *dt_end)
{
	int y1, m1, d1, H1, M1;
	int y2, m2, d2, H2, M2;

	if (sscanf (str, "%d-%d-%d_%d:%d,%d-%d-%d_%d:%d",
	            &y1, &m1, &d1, &H1, &M1,
	            &y2, &m2, &d2, &H2, &M2) != 10) {
		fprintf (stderr, "Invalid range format. Use: YYYY-MM-DD_HH:MM,YYYY-MM-DD_HH:MM\n");
		return -1;
	}

	dt_start->year = (uint16_t)y1; dt_start->month = (uint8_t)m1;
	dt_start->day  = (uint8_t)d1;  dt_start->hour  = (uint8_t)H1;
	dt_start->minute = (uint8_t)M1; dt_start->second = 0;

	dt_end->year = (uint16_t)y2; dt_end->month = (uint8_t)m2;
	dt_end->day  = (uint8_t)d2;  dt_end->hour  = (uint8_t)H2;
	dt_end->minute = (uint8_t)M2; dt_end->second = 0;
	return 0;
}

static void usage (const char *progname)
{
	fprintf (stderr,
		"Usage: %s [options]\n"
		"\n"
		"Transport:\n"
		"  -s PORT       Serial port (e.g. /dev/ttyS2, default: %s)\n"
		"  -b BAUD       Baud rate (default: %d)\n"
		"  -t HOST       TCP/IP host address\n"
		"  -p PORT       TCP port (default: %d)\n"
		"\n"
		"Load Profile:\n"
		"  -1 START,END  Read LP1 (format: YYYY-MM-DD_HH:MM,YYYY-MM-DD_HH:MM)\n"
		"  -2 START,END  Read LP2\n"
		"  -c FILE       Column multiplier map file\n"
		"\n"
		"Output:\n"
		"  -o DIR        Output directory (default: current dir)\n"
		"  -O FILE       Custom LP output filename\n"
		"  -R FILE       Meter values report file\n"
		"  -L FILE       Diagnostic log file\n"
		"\n"
		"Options:\n"
		"  -n            Skip full meter read (LP only)\n"
		"  -d            Enable object tree discovery\n"
		"  -v            Verbose output (hex dumps)\n"
		"  -h            Show this help\n"
		"\nRuntime: /etc/zmd402_dlms.cfg (override with ZMD402_DLMS_CONFIG)\n"
		"  working_directory is the base for relative map/output/report/log paths.\n",
		progname,
		SERIAL_DEFAULT_PORT,
		SERIAL_DEFAULT_BAUD,
		DEFAULT_TCP_PORT);
}

/* ------------------------------------------------------------------ */
/* Object tree discovery short name batches (from MAP110 log)           */
/* ------------------------------------------------------------------ */

/* Step 8: 6 batches of 45 short names each (270 total) */
static const uint16_t obj_tree_batch1[] = {
	0x0008,
	0x0010,
	0x0018,
	0x0020,
	0x0028,
	0x0030,
	0x0038,
	0x0040,
	0x0048,
	0x0050,
	0x0058,
	0x0060,
	0x0068,
	0x0070,
	0x0078,
	0x0080,
	0x0088,
	0x0090,
	0x0098,
	0x00A0,
	0x00A8,
	0x00B0,
	0x00B8,
	0x00C0,
	0x00C8,
	0x00D0,
	0x00D8,
	0x00E0,
	0x00E8,
	0x00F0,
	0x00F8,
	0x0100,
	0x0108,
	0x0110,
	0x0118,
	0x0120,
	0x0128,
	0x0130,
	0x0138,
	0x0140,
	0x0148,
	0x0150,
	0x0158,
	0x0160,
	0x0168
};
static const uint16_t obj_tree_batch2[] = {
	0x0170,
	0x0178,
	0x0180,
	0x0188,
	0x0190,
	0x0198,
	0x01A0,
	0x01A8,
	0x01B0,
	0x01B8,
	0x01C0,
	0x01C8,
	0x01D0,
	0x01D8,
	0x01E0,
	0x01E8,
	0x01F0,
	0x01F8,
	0x0200,
	0x0208,
	0x0210,
	0x0218,
	0x0220,
	0x0228,
	0x0230,
	0x0238,
	0x0240,
	0x0248,
	0x0250,
	0x0258,
	0x0260,
	0x0268,
	0x0270,
	0x0278,
	0x0280,
	0x0288,
	0x0290,
	0x0298,
	0x02A0,
	0x02A8,
	0x02B0,
	0x02B8,
	0x02C0,
	0x02C8,
	0x02D0
};
static const uint16_t obj_tree_batch3[] = {
	0x02D8,
	0x02E0,
	0x02E8,
	0x02F0,
	0x02F8,
	0x0300,
	0x0308,
	0x0310,
	0x0318,
	0x0320,
	0x0328,
	0x0330,
	0x0338,
	0x0340,
	0x0348,
	0x0350,
	0x0358,
	0x0360,
	0x0368,
	0x0370,
	0x0378,
	0x0380,
	0x0388,
	0x0390,
	0x0398,
	0x03A0,
	0x03A8,
	0x03B0,
	0x03B8,
	0x03C0,
	0x03C8,
	0x03D0,
	0x03D8,
	0x03E0,
	0x03E8,
	0x03F0,
	0x03F8,
	0x0400,
	0x0408,
	0x0410,
	0x0418,
	0x0420,
	0x0428,
	0x0430,
	0x0438
};
static const uint16_t obj_tree_batch4[] = {
	0x0440,
	0x0448,
	0x0450,
	0x0458,
	0x0460,
	0x0468,
	0x0470,
	0x0478,
	0x0480,
	0x0488,
	0x0490,
	0x0498,
	0x04A0,
	0x04A8,
	0x04B0,
	0x04B8,
	0x04C0,
	0x04C8,
	0x04D0,
	0x04D8,
	0x04E0,
	0x04E8,
	0x04F0,
	0x04F8,
	0x0500,
	0x0508,
	0x0510,
	0x0518,
	0x0520,
	0x0528,
	0x0530,
	0x0538,
	0x0540,
	0x0548,
	0x0550,
	0x0558,
	0x0560,
	0x0568,
	0x0570,
	0x0578,
	0x0580,
	0x0588,
	0x0590,
	0x0598,
	0x05A0
};
static const uint16_t obj_tree_batch5[] = {
	0x05A8,
	0x05B0,
	0x05B8,
	0x05C0,
	0x05C8,
	0x05D0,
	0x05D8,
	0x05E0,
	0x05E8,
	0x05F0,
	0x05F8,
	0x0600,
	0x0608,
	0x0610,
	0x0618,
	0x0620,
	0x0628,
	0x0630,
	0x0638,
	0x0640,
	0x0648,
	0x0650,
	0x0658,
	0x0660,
	0x0668,
	0x0670,
	0x0678,
	0x0680,
	0x0688,
	0x0690,
	0x0698,
	0x06A0,
	0x06A8,
	0x06B0,
	0x06B8,
	0x06C0,
	0x06C8,
	0x06D0,
	0x06D8,
	0x06E0,
	0x06E8,
	0x06F0,
	0x06F8,
	0x0700,
	0x0708
};
static const uint16_t obj_tree_batch6[] = {
	0x0710,
	0x0718,
	0x0720,
	0x0728,
	0x0730,
	0x0738,
	0x0740,
	0x0748,
	0x0750,
	0x0758,
	0x0760,
	0x0768,
	0x0770,
	0x0778,
	0x0780,
	0x0788,
	0x0790,
	0x0798,
	0x07A0,
	0x07A8,
	0x07B0,
	0x07B8,
	0x07C0,
	0x07C8,
	0x07D0,
	0x07D8,
	0x07E0,
	0x07E8,
	0x07F0,
	0x07F8,
	0x0800,
	0x0808,
	0x0810,
	0x0818,
	0x0820,
	0x0828,
	0x0830,
	0x0838,
	0x0840,
	0x0848,
	0x0850,
	0x0858,
	0x0860,
	0x0868,
	0x0870
};

static const uint16_t *obj_tree_batches[] = {
	obj_tree_batch1,
	obj_tree_batch2,
	obj_tree_batch3,
	obj_tree_batch4,
	obj_tree_batch5,
	obj_tree_batch6
};
#define OBJ_TREE_BATCH_SIZE  45
#define OBJ_TREE_NUM_BATCHES 6

/* ------------------------------------------------------------------ */
/* main                                                                 */
/* ------------------------------------------------------------------ */

int main (int argc, char *argv[])
{
	const char *port    = SERIAL_DEFAULT_PORT;
	int         baud    = SERIAL_DEFAULT_BAUD;
	const char *tcp_host_arg = NULL; /* -t HOST */
	int         tcp_port = DEFAULT_TCP_PORT;
	int         verbose = 0;
	int         discover = 0;
	int         skip_meter_read = 0; /* -n */
	const char *lp1_range_str = NULL; /* -1 START,END */
	const char *lp2_range_str = NULL; /* -2 START,END */
	const char *map_file  = NULL;   /* -c column_map.csv */
	const char *out_dir   = NULL;   /* -o output directory */
	const char *out_file  = NULL;   /* -O custom LP output filename */
	const char *report_file = NULL; /* -R meter values report file */
	const char *log_file  = NULL;   /* -L logfile.txt */
	int         log_flushed = 0;    /* guard against double-flush */
	int         exit_status = 0;
	int         opt;

	dlms_datetime_t dt_lp1_start, dt_lp1_end;
	dlms_datetime_t dt_lp2_start, dt_lp2_end;
	int     do_lp1 = 0, do_lp2 = 0;
	lp_capture_def_t lp_cap;
	uint8_t pdu[DLMS_MAX_PDU];
	size_t  pdu_len;
	int     rc;
	char    meter_type[16] = "";    /* firmware type, e.g. "B32", "B40" */
	char    meter_serial[32] = "";  /* meter serial, e.g. "LGZ75159913" */
	uint16_t vaa_name = 0;        /* association SN base from AARE */
	dlms_obj_list_t obj_list;
	int     have_obj_list = 0;    /* 1 if object list was read */
	lp_col_map_t col_map;
	int     have_col_map = 0;     /* 1 if column map loaded */
	dlms_datetime_t meter_time;
	int     have_meter_time = 0;  /* 1 if clock was read */

	/* ---- Parse CLI arguments (aligned with prometer100_dlms) ---- */
	while ((opt = getopt (argc, argv, "s:b:t:p:1:2:c:o:O:R:L:ndvh")) != -1) {
		switch (opt) {
		case 's': port      = optarg; break;
		case 'b': baud      = atoi (optarg); break;
		case 't': tcp_host_arg = optarg; break;
		case 'p': tcp_port  = atoi (optarg); break;
		case '1': lp1_range_str = optarg; break;
		case '2': lp2_range_str = optarg; break;
		case 'c': map_file  = optarg; break;
		case 'o': out_dir   = optarg; break;
		case 'O': out_file  = optarg; break;
		case 'R': report_file = optarg; break;
		case 'L': log_file  = optarg; break;
		case 'n': skip_meter_read = 1; break;
		case 'd': discover  = 1; break;
		case 'v': verbose   = 1; break;
		case 'h':
		default:
			usage (argv[0]);
			return (opt == 'h') ? 0 : 1;
		}
	}

	if (zmd402_dlms_runtime_initialize() != 0) return 1;

	/* Parse LP date ranges */
	if (lp1_range_str) {
		if (parse_lp_range (lp1_range_str, &dt_lp1_start, &dt_lp1_end) != 0) {
			fprintf (stderr, "Error: invalid LP1 range '%s'\n", lp1_range_str);
			return 1;
		}
		do_lp1 = 1;
	}
	if (lp2_range_str) {
		if (parse_lp_range (lp2_range_str, &dt_lp2_start, &dt_lp2_end) != 0) {
			fprintf (stderr, "Error: invalid LP2 range '%s'\n", lp2_range_str);
			return 1;
		}
		do_lp2 = 1;
	}

	g_verbose = verbose;

	log_msg ("ZMD402 DLMS Reader");
	if (tcp_host_arg)
		log_msg ("  Transport: TCP %s:%d", tcp_host_arg, tcp_port);
	else
		log_msg ("  Transport: Serial %s @ %d baud", port, baud);
	if (do_lp1)
		log_msg ("  LP1 range: %04d-%02d-%02d %02d:%02d:%02d -> %04d-%02d-%02d %02d:%02d:%02d",
			dt_lp1_start.year, dt_lp1_start.month, dt_lp1_start.day,
			dt_lp1_start.hour, dt_lp1_start.minute, dt_lp1_start.second,
			dt_lp1_end.year, dt_lp1_end.month, dt_lp1_end.day,
			dt_lp1_end.hour, dt_lp1_end.minute, dt_lp1_end.second);
	if (do_lp2)
		log_msg ("  LP2 range: %04d-%02d-%02d %02d:%02d:%02d -> %04d-%02d-%02d %02d:%02d:%02d",
			dt_lp2_start.year, dt_lp2_start.month, dt_lp2_start.day,
			dt_lp2_start.hour, dt_lp2_start.minute, dt_lp2_start.second,
			dt_lp2_end.year, dt_lp2_end.month, dt_lp2_end.day,
			dt_lp2_end.hour, dt_lp2_end.minute, dt_lp2_end.second);

	/* ---- Install SIGINT handler ---- */
	{
		struct sigaction sa;
		memset (&sa, 0, sizeof (sa));
		sa.sa_handler = sigint_handler;
		sigaction (SIGINT, &sa, NULL);
	}

	/* ---- Open transport ---- */
	int fd;
	if (tcp_host_arg) {
		fd = transport_open_tcp (tcp_host_arg, tcp_port);
		if (fd < 0) {
			log_msg ("Failed to connect to %s:%d", tcp_host_arg, tcp_port);
			return 1;
		}
	} else {
		fd = transport_open_serial (port, baud);
		if (fd < 0) {
			log_msg ("Failed to open serial port %s", port);
			return 1;
		}
	}

	hdlc_init (&g_ctx, fd, TRANSPORT_DEFAULT_TIMEOUT);
	log_msg ("Transport opened");

	    /* ============================================================== */
	    /* Step 1: SNRM → UA (link setup)                                  */
	    /* ============================================================== */
	log_msg ("[Step 1] HDLC link setup (SNRM)...");
	rc = hdlc_connect (&g_ctx);
	if (rc < 0) {
		log_msg ("HDLC connect failed");
		serial_close (fd);
		return 1;
	}
	g_connected = 1;
	log_msg ("HDLC link established (max_info_send=%d, max_info_recv=%d)",
		g_ctx.max_info_send,
		g_ctx.max_info_recv);

	if (g_quit) goto shutdown;

	    /* ============================================================== */
	    /* Step 2: AARQ → AARE (DLMS association)                          */
	    /* ============================================================== */
	log_msg ("[Step 2] DLMS association (AARQ)...");
	pdu_len = dlms_build_aarq (pdu);
	rc = dlms_transact (&g_ctx, pdu, pdu_len);
	if (rc < 0) goto shutdown;

	if (dlms_parse_aare (g_ctx.reasm_buf, (size_t)rc) != 0) {
		log_msg ("DLMS association failed");
		goto shutdown;
	}
	dlms_parse_aare_vaa (g_ctx.reasm_buf, (size_t)rc, &vaa_name);

	if (g_quit) goto shutdown;

	    /* ============================================================== */
	    /* Step 3: Read meter serial number + type                         */
	    /* ============================================================== */
	{
		static const uint16_t sn_id[] = { SN_METER_SERIAL_1, SN_METER_SERIAL_2 };
		log_msg ("[Step 3] Reading meter serial number and type...");
		pdu_len = dlms_build_read_request (pdu, sn_id, 2);
		rc = dlms_transact (&g_ctx, pdu, pdu_len);
		if (rc > 0) {
			dlms_parse_read_response (g_ctx.reasm_buf, (size_t)rc, NULL);
			dlms_extract_meter_serial (g_ctx.reasm_buf, (size_t)rc,
				meter_serial, sizeof (meter_serial));
			dlms_extract_meter_type (g_ctx.reasm_buf, (size_t)rc,
				meter_type, sizeof (meter_type));
			if (meter_serial[0])
				log_msg ("Meter serial: %s", meter_serial);
		}
	}

	/* Load column map now that meter type is known (load for LP1 by default;
	   LP2 will reload later if needed) */
	if (map_file && meter_type[0] && do_lp1) {
		memset (&col_map, 0, sizeof (col_map));
		if (dlms_load_column_map (map_file, meter_type, 1, &col_map) > 0)
			have_col_map = 1;
	}

	if (g_quit) goto shutdown;

	    /* ============================================================== */
	    /* Step 4: Read firmware identification                            */
	    /* ============================================================== */
	{
		static const uint16_t sn_fw[] = { SN_FIRMWARE_ID };
		log_msg ("[Step 4] Reading firmware identification...");
		pdu_len = dlms_build_read_request (pdu, sn_fw, 1);
		rc = dlms_transact (&g_ctx, pdu, pdu_len);
		if (rc > 0) {
			dlms_parse_read_response (g_ctx.reasm_buf, (size_t)rc, NULL);
		}
	}
	if (g_quit) goto shutdown;

	    /* ============================================================== */
	    /* Step 5: Read configuration register                             */
	    /* ============================================================== */
	{
		static const uint16_t sn_cfg[] = { SN_CONFIG_REG };
		log_msg ("[Step 5] Reading configuration register...");
		pdu_len = dlms_build_read_request (pdu, sn_cfg, 1);
		rc = dlms_transact (&g_ctx, pdu, pdu_len);
		if (rc > 0) {
			dlms_parse_read_response (g_ctx.reasm_buf, (size_t)rc, NULL);
		}
	}
	if (g_quit) goto shutdown;

	    /* ============================================================== */
	    /* Step 5b: Read association object list (for scaler discovery)    */
	    /* ============================================================== */
	if (vaa_name != 0) {
		uint16_t sn_objlist = vaa_name + 0x08;  /* attr 2 = object_list */
		log_msg ("[Step 5b] Reading association object list (SN=0x%04X)...",
			sn_objlist);
		pdu_len = dlms_build_read_request (pdu, &sn_objlist, 1);
		rc = dlms_transact (&g_ctx, pdu, pdu_len);
		if (rc > 0) {
			memset (&obj_list, 0, sizeof (obj_list));
			if (dlms_parse_object_list (g_ctx.reasm_buf, (size_t)rc,
				&obj_list) > 0)
				have_obj_list = 1;
		}
		if (!have_obj_list)
			log_msg ("  Object list read failed — using OBIS heuristics");
	}
	if (g_quit) goto shutdown;

	    /* ============================================================== */
	    /* Step 5c: Read meter clock                                       */
	    /* ============================================================== */
	if (have_obj_list) {
		static const uint8_t obis_clock[] = { 0, 0, 1, 0, 0, 0xFF };
		uint16_t clock_sn;
		if (dlms_find_object_sn (&obj_list, 8, obis_clock, &clock_sn) == 0) {
			uint16_t clock_time_sn = clock_sn + 0x08;  /* attribute 2 */
			log_msg ("[Step 5c] Reading meter clock (base=0x%04X, attr2=0x%04X)...",
				clock_sn, clock_time_sn);
			pdu_len = dlms_build_read_request (pdu, &clock_time_sn, 1);
			rc = dlms_transact (&g_ctx, pdu, pdu_len);
			if (rc > 0) {
				hex_dump ("Clock response", g_ctx.reasm_buf, (size_t)rc);
				/* Find the 12-byte octet-string in the ReadResponse */
				const uint8_t *rp = g_ctx.reasm_buf;
				const uint8_t *rend = rp + (size_t)rc;
				/* Skip LLC + ReadResponse header to data */
				if (rp + 3 < rend && rp[0] == 0xE6 && rp[1] == 0xE7)
					rp += 3;  /* skip LLC */
				if (rp < rend && *rp == DLMS_TAG_READ_RSP) rp++;
				if (rp < rend) rp++;  /* item count */
				if (rp < rend && *rp == 0x00) rp++;  /* data-access-result */
				/* Expect octet-string tag 0x09, length 0x0C (12) */
				if (rp + 14 <= rend && rp[0] == 0x09 && rp[1] == 0x0C) {
					dlms_decode_datetime (rp + 2, &meter_time);
					have_meter_time = 1;
					log_msg ("Meter time: %04d-%02d-%02d %02d:%02d:%02d",
						meter_time.year, meter_time.month, meter_time.day,
						meter_time.hour, meter_time.minute, meter_time.second);
				} else {
					log_msg ("  Could not parse clock response (next bytes: %02X %02X)",
						(rp < rend) ? rp[0] : 0,
						(rp + 1 < rend) ? rp[1] : 0);
				}
			} else {
				log_msg ("  Clock read failed (rc=%d)", rc);
			}
		} else {
			log_msg ("[Step 5c] Clock object (class=8, 0.0.1.0.0.255) not found in %d objects",
				obj_list.count);
		}
	} else {
		log_msg ("[Step 5c] Skipped — no object list available");
	}
	if (g_quit) goto shutdown;

	    /* ============================================================== */
	    /* Step 6: Read LP capture object definitions (LP1 by default)     */
	    /* ============================================================== */
	if (do_lp1 || do_lp2) {
		int lp_for_cap = do_lp1 ? 1 : 2;
		uint16_t sn_lp_cap[3];
		if (lp_for_cap == 2) {
			int is_b32 = (strstr (meter_type, "B32") != NULL);
			sn_lp_cap[0] = is_b32 ? SN_LP2_CAPTURE_1_B32 : SN_LP2_CAPTURE_1_B40;
			sn_lp_cap[1] = is_b32 ? SN_LP2_CAPTURE_2_B32 : SN_LP2_CAPTURE_2_B40;
			log_msg ("  LP2 SN addresses: capture=0x%04X entries=0x%04X (%s)",
				sn_lp_cap[0], sn_lp_cap[1], is_b32 ? "B32" : "B40");
		} else {
			sn_lp_cap[0] = SN_LP1_CAPTURE_1;
			sn_lp_cap[1] = SN_LP1_CAPTURE_2;
		}
		sn_lp_cap[2] = SN_LP_CAPTURE_3;
		log_msg ("[Step 6] Reading LP%d capture object definitions...", lp_for_cap);
		pdu_len = dlms_build_read_request (pdu, sn_lp_cap, 3);
		rc = dlms_transact (&g_ctx, pdu, pdu_len);
		if (rc > 0) {
			dlms_parse_read_response (g_ctx.reasm_buf, (size_t)rc, NULL);
			memset (&lp_cap, 0, sizeof (lp_cap));
			dlms_parse_capture_objects (g_ctx.reasm_buf, (size_t)rc, &lp_cap);
		}
	} else {
		log_msg ("[Step 6] LP capture skipped (no -1/-2 specified)");
		memset (&lp_cap, 0, sizeof (lp_cap));
	}
	if (g_quit) goto shutdown;

	    /* ============================================================== */
	    /* Step 6b: Read scaler_unit for LP register columns               */
	    /* ============================================================== */
	if (have_obj_list && lp_cap.count > 0) {
		uint16_t scaler_sns[LP_MAX_CAPTURE_OBJECTS];
		int      scaler_idx[LP_MAX_CAPTURE_OBJECTS];
		int      num_scalers = 0;
		int      ci;

		for (ci = 0; ci < lp_cap.count; ci++) {
			uint16_t cid = lp_cap.obj[ci].class_id;
			int scaler_attr = 0;
			uint16_t base_sn;

			if (cid == 3 || cid == 4)
				scaler_attr = 3;   /* Register / ExtendedRegister */
			else if (cid == 5)
				scaler_attr = 4;   /* DemandRegister */
			else
				continue;

			if (dlms_find_object_sn (&obj_list, cid, lp_cap.obj[ci].obis,
				&base_sn) == 0) {
				scaler_sns[num_scalers] = base_sn + (scaler_attr - 1) * 8;
				scaler_idx[num_scalers] = ci;
				num_scalers++;
			}
		}

		if (num_scalers > 0) {
			log_msg ("[Step 6b] Reading scaler_unit for %d registers...",
				num_scalers);
			pdu_len = dlms_build_read_request (pdu, scaler_sns, num_scalers);
			rc = dlms_transact (&g_ctx, pdu, pdu_len);
			if (rc > 0) {
				dlms_parse_scaler_units (g_ctx.reasm_buf, (size_t)rc,
					&lp_cap, scaler_idx, num_scalers);
				log_msg ("  Scalers read OK");
			} else {
				log_msg ("  Scaler read failed — using OBIS heuristics");
			}
		}

		/* Propagate known scaler to columns missing from object list */
		dlms_propagate_scalers (&lp_cap);
	}
	if (g_quit) goto shutdown;

	    /* ============================================================== */
	    /* Step 7: Read additional meter identification                    */
	    /* ============================================================== */
	{
		static const uint16_t sn_mid[] = { SN_METER_ID };
		log_msg ("[Step 7] Reading meter identification...");
		pdu_len = dlms_build_read_request (pdu, sn_mid, 1);
		rc = dlms_transact (&g_ctx, pdu, pdu_len);
		if (rc > 0) {
			dlms_parse_read_response (g_ctx.reasm_buf, (size_t)rc, NULL);
		}
	}
	if (g_quit) goto shutdown;

	    /* ============================================================== */
	    /* Step 8: Object tree discovery (optional, -d flag)               */
	    /* ============================================================== */
	if (discover) {
		int bi;
		log_msg ("[Step 8] Object tree discovery (%d batches of %d)...",
			OBJ_TREE_NUM_BATCHES,
			OBJ_TREE_BATCH_SIZE);
		for (bi = 0; bi < OBJ_TREE_NUM_BATCHES && !g_quit; bi++) {
			log_msg ("  Batch %d/%d...", bi + 1, OBJ_TREE_NUM_BATCHES);
			pdu_len = dlms_build_read_request (pdu, obj_tree_batches[bi], OBJ_TREE_BATCH_SIZE);
			rc = dlms_transact (&g_ctx, pdu, pdu_len);
			if (rc > 0) {
				dlms_parse_read_response (g_ctx.reasm_buf, (size_t)rc, NULL);
			}
			if (rc < 0) {
				log_msg ("  Batch %d failed — continuing", bi + 1);
			}
		}
	}
	else {
		log_msg ("[Step 8] Object tree discovery skipped (use -d to enable)");
	}
	if (g_quit) goto shutdown;

	    /* ============================================================== */
	    /* Step 9: Full meter read (MAP110-compatible)                      */
	    /* ============================================================== */
	if (!skip_meter_read && have_obj_list) {
		static meter_read_t mr;  /* static — too large for stack */
		int mr_count, bi, batch_n;
		uint16_t batch_sns[MR_BATCH_SIZE];
		int      batch_idx[MR_BATCH_SIZE];

		log_msg ("[Step 9] Full meter read...");
		mr_count = meter_read_init (&mr, &obj_list);

		/* Phase 1: read values (attr 2) in batches */
		log_msg ("  Reading values (%d registers)...", mr_count);
		for (bi = 0; bi < mr_count && !g_quit; ) {
			batch_n = 0;
			while (bi < mr_count && batch_n < MR_BATCH_SIZE) {
				batch_sns[batch_n] = mr_value_sn (mr.reg[bi].base_sn);
				batch_idx[batch_n] = bi;
				batch_n++;
				bi++;
			}
			pdu_len = dlms_build_read_request (pdu, batch_sns, batch_n);
			rc = dlms_transact (&g_ctx, pdu, pdu_len);
			if (rc > 0)
				meter_read_parse_batch (g_ctx.reasm_buf, (size_t)rc,
					mr.reg, batch_idx, batch_n, 0);
		}

		/* Phase 2: read scaler_units for classes 3/4/5 */
		if (!g_quit) {
			log_msg ("  Reading scaler_units...");
			for (bi = 0; bi < mr_count && !g_quit; ) {
				batch_n = 0;
				while (bi < mr_count && batch_n < MR_BATCH_SIZE) {
					uint16_t ssn = mr_scaler_sn (mr.reg[bi].base_sn,
						mr.reg[bi].class_id);
					if (ssn != 0) {
						batch_sns[batch_n] = ssn;
						batch_idx[batch_n] = bi;
						batch_n++;
					}
					bi++;
				}
				if (batch_n > 0) {
					pdu_len = dlms_build_read_request (pdu, batch_sns, batch_n);
					rc = dlms_transact (&g_ctx, pdu, pdu_len);
					if (rc > 0)
						meter_read_parse_batch (g_ctx.reasm_buf, (size_t)rc,
							mr.reg, batch_idx, batch_n, 1);
				}
			}
		}

		/* Phase 3: format and output report */
		if (!g_quit) {
			FILE *rpt_out = NULL;
			char rpt_name[ZMD402_DLMS_PATH_CAPACITY];
			time_t now = time (NULL);
			struct tm *lt = localtime (&now);
			if (zmd_report_path (rpt_name, sizeof (rpt_name), report_file,
				out_dir, meter_serial, lt) != 0) {
				log_msg ("Meter report output filename is too long");
				exit_status = 1;
				goto shutdown;
			}

			rpt_out = fopen (rpt_name, "w");
			if (!rpt_out) {
				log_msg ("Warning: cannot open %s, falling back to stdout", rpt_name);
				rpt_out = stdout;
			}

			meter_read_format (&mr, rpt_out, meter_serial, meter_type);

			if (rpt_out != stdout) {
				fclose (rpt_out);
				log_msg ("Meter values report: %s", rpt_name);
			}
		}

		log_msg ("[Step 9] Meter read complete");
	} else if (skip_meter_read) {
		log_msg ("[Step 9] Full meter read skipped (-n flag)");
	} else {
		log_msg ("[Step 9] Full meter read skipped (no object list)");
	}
	if (g_quit) goto shutdown;

	    /* ============================================================== */
	    /* Step 10: Load Profile data (only if -1 or -2 specified)         */
	    /* ============================================================== */
	if (do_lp1 && !g_quit) {
		FILE *csv_out;
		uint16_t sn_lp_data = SN_LP1_DATA;
		log_msg ("[Step 10] Reading LP1 data...");
		pdu_len = dlms_build_lp_request (pdu, sn_lp_data, &dt_lp1_start, &dt_lp1_end);
		hex_dump ("LP1 request PDU", pdu, pdu_len);

		rc = dlms_transact (&g_ctx, pdu, pdu_len);
		if (rc > 0) {
			log_msg ("LP1 data received: %d bytes reassembled", rc);
			{
				char outname[ZMD402_DLMS_PATH_CAPACITY];
				if (zmd_lp_path (outname, sizeof (outname), out_file,
					out_dir, meter_serial, 1, &dt_lp1_end) != 0) {
					log_msg ("LP1 output filename is too long");
					exit_status = 1;
					goto shutdown;
				}
				csv_out = fopen (outname, "w");
				if (!csv_out) {
					log_msg ("Warning: cannot open %s, falling back to stdout", outname);
					csv_out = stdout;
				} else {
					log_msg ("LP1 output file: %s", outname);
				}
			}
			{
				const char *ns = meter_serial;
				while (*ns && isalpha ((unsigned char)*ns)) ns++;
				if (!*ns) ns = "UNKNOWN";
				fprintf (csv_out, "Meter Serial No. : %s\n", ns);
				fprintf (csv_out, "Company Number :\n");
				{
					time_t now = time (NULL);
					struct tm *lt = localtime (&now);
					fprintf (csv_out, "Modem Time : %04d-%02d-%02d %02d:%02d:%02d\n",
						lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday,
						lt->tm_hour, lt->tm_min, lt->tm_sec);
				}
				if (have_meter_time)
					fprintf (csv_out, "Meter Time : %04d-%02d-%02d %02d:%02d:%02d\n",
						meter_time.year, meter_time.month, meter_time.day,
						meter_time.hour, meter_time.minute, meter_time.second);
				else
					fprintf (csv_out, "Meter Time :\n");
				fprintf (csv_out, "\n");
			}
			if (dlms_parse_lp_data (g_ctx.reasm_buf, (size_t)rc, csv_out, &lp_cap,
				have_col_map ? &col_map : NULL) < 0) exit_status = 1;
			if (csv_out != stdout && fclose (csv_out) != 0) exit_status = 1;
			log_msg ("LP1 data output complete");
		} else {
			log_msg ("LP1 data read failed");
		}
	}

	if (do_lp2 && !g_quit) {
		FILE *csv_out;
		int is_b32 = (strstr (meter_type, "B32") != NULL);
		uint16_t sn_lp_data = is_b32 ? SN_LP2_DATA_B32 : SN_LP2_DATA_B40;
		log_msg ("[Step 10] Reading LP2 data...");
		log_msg ("  LP2 buffer SN: 0x%04X (%s)", sn_lp_data, is_b32 ? "B32" : "B40");
		pdu_len = dlms_build_lp_request (pdu, sn_lp_data, &dt_lp2_start, &dt_lp2_end);
		hex_dump ("LP2 request PDU", pdu, pdu_len);

		rc = dlms_transact (&g_ctx, pdu, pdu_len);
		if (rc > 0) {
			log_msg ("LP2 data received: %d bytes reassembled", rc);
			{
				char outname[ZMD402_DLMS_PATH_CAPACITY];
				if (zmd_lp_path (outname, sizeof (outname), NULL,
					out_dir, meter_serial, 2, &dt_lp2_end) != 0) {
					log_msg ("LP2 output filename is too long");
					exit_status = 1;
					goto shutdown;
				}
			csv_out = fopen (outname, "w");
			if (!csv_out) {
				log_msg ("Warning: cannot open %s, falling back to stdout", outname);
				csv_out = stdout;
			} else {
				log_msg ("LP2 output file: %s", outname);
			}
		}
		/* Write file header (same format as LP1 / template) */
		{
			const char *ns = meter_serial;
			while (*ns && isalpha ((unsigned char)*ns)) ns++;
			if (!*ns) ns = "UNKNOWN";
			fprintf (csv_out, "Meter Serial No. : %s\n", ns);
			fprintf (csv_out, "Company Number :\n");
			{
				time_t now = time (NULL);
				struct tm *lt = localtime (&now);
				fprintf (csv_out, "Modem Time : %04d-%02d-%02d %02d:%02d:%02d\n",
					lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday,
					lt->tm_hour, lt->tm_min, lt->tm_sec);
			}
			if (have_meter_time)
				fprintf (csv_out, "Meter Time : %04d-%02d-%02d %02d:%02d:%02d\n",
					meter_time.year, meter_time.month, meter_time.day,
					meter_time.hour, meter_time.minute, meter_time.second);
			else
				fprintf (csv_out, "Meter Time :\n");
			fprintf (csv_out, "\n");
		}
		/* Reload column map for LP2 if needed */
			if (map_file && meter_type[0]) {
				lp_col_map_t col_map2;
				memset (&col_map2, 0, sizeof (col_map2));
				if (dlms_load_column_map (map_file, meter_type, 2, &col_map2) > 0) {
					if (dlms_parse_lp_data (g_ctx.reasm_buf, (size_t)rc, csv_out, &lp_cap, &col_map2) < 0)
						exit_status = 1;
				} else {
					if (dlms_parse_lp_data (g_ctx.reasm_buf, (size_t)rc, csv_out, &lp_cap, NULL) < 0)
						exit_status = 1;
				}
			} else {
				if (dlms_parse_lp_data (g_ctx.reasm_buf, (size_t)rc, csv_out, &lp_cap, NULL) < 0)
					exit_status = 1;
			}
			if (csv_out != stdout && fclose (csv_out) != 0) exit_status = 1;
			log_msg ("LP2 data output complete");
		} else {
			log_msg ("LP2 data read failed");
		}
	}

	/* Flush log buffer to file now that LP data is read */
	if (log_file && !log_flushed) {
		if (log_flush_to_file (log_file) != 0) exit_status = 1;
		log_flushed = 1;
	}

	    /* ============================================================== */
	    /* Step 11: Disconnect                                              */
	    /* ============================================================== */
shutdown:
	log_msg ("[Step 11] Disconnecting...");
	if (g_connected) {
		hdlc_disconnect (&g_ctx);
		g_connected = 0;
	}
	transport_close (fd);
	g_ctx.fd = -1;

	log_msg ("Done.");

	/* Safety-net flush for early abort (SIGINT / errors) */
	if (log_file && !log_flushed) {
		if (log_flush_to_file (log_file) != 0) exit_status = 1;
		log_flushed = 1;
	}

	log_buf_free ();
	return 0;
}

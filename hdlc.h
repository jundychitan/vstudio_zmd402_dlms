#ifndef HDLC_H
#define HDLC_H

#include <stdint.h>
#include <stddef.h>

/* HDLC constants */
#define HDLC_FLAG           0x7E
#define HDLC_CLIENT_ADDR    16      /* MAP110 client address */
#define HDLC_SERVER_ADDR    1       /* ZMD402 meter address */
#define HDLC_CLIENT_BYTE    0x21    /* (16 << 1) | 1 */
#define HDLC_SERVER_BYTE    0x03    /* (1 << 1) | 1 */

/* Control byte values */
#define HDLC_CTRL_SNRM      0x93    /* SNRM with P=1 */
#define HDLC_CTRL_DISC      0x53    /* DISC with P=1 */
#define HDLC_CTRL_UA        0x73    /* UA with F=1 */

/* Frame format type A (upper nibble) */
#define HDLC_FORMAT_TYPE_A  0xA000

/* Max frame / info sizes */
#define HDLC_MAX_FRAME_SIZE 300
#define HDLC_MAX_INFO_SIZE  248     /* Negotiated */
#define HDLC_HEADER_SIZE    7       /* Format(2) + Dest(1) + Src(1) + Ctrl(1) + HCS(2) */
#define HDLC_TRAILER_SIZE   2       /* FCS(2) */
#define HDLC_OVERHEAD        (HDLC_HEADER_SIZE + HDLC_TRAILER_SIZE) /* 9 bytes */

/* Reassembly buffer for segmented receives (LP data can be large) */
#define HDLC_REASM_BUF_SIZE 65536

/* Frame types */
typedef enum {
    HDLC_FRAME_UNKNOWN = 0,
    HDLC_FRAME_SNRM,
    HDLC_FRAME_UA,
    HDLC_FRAME_DISC,
    HDLC_FRAME_I,
    HDLC_FRAME_RR,
    HDLC_FRAME_RNR,
    HDLC_FRAME_FRMR
} hdlc_frame_type_t;

/* Parsed frame structure */
typedef struct {
    hdlc_frame_type_t type;
    uint8_t  src_addr;
    uint8_t  dst_addr;
    uint8_t  control;
    int      segmented;         /* format field segmentation bit */
    uint8_t  recv_seq;          /* N(R) for I/RR frames */
    uint8_t  send_seq;          /* N(S) for I frames */
    int      poll_final;        /* P/F bit */
    uint8_t  info[HDLC_MAX_FRAME_SIZE];
    size_t   info_len;
    int      valid;             /* FCS check passed */
} hdlc_frame_t;

/* HDLC connection context */
typedef struct {
    uint8_t  send_seq;          /* V(S) — our send sequence number */
    uint8_t  recv_seq;          /* V(R) — our receive sequence number */
    int      max_info_send;     /* max info field we can send */
    int      max_info_recv;     /* max info field meter can send */
    int      fd;                /* serial port fd */
    int      timeout_ms;        /* receive timeout */
    /* Reassembly buffer */
    uint8_t  reasm_buf[HDLC_REASM_BUF_SIZE];
    size_t   reasm_len;
} hdlc_ctx_t;

/* Initialize HDLC context */
void hdlc_init(hdlc_ctx_t *ctx, int fd, int timeout_ms);

/* Build frames into buf. Returns frame length (including flags). */
size_t hdlc_build_snrm(uint8_t *buf);
size_t hdlc_build_disc(uint8_t *buf);
size_t hdlc_build_rr(hdlc_ctx_t *ctx, uint8_t *buf);
size_t hdlc_build_iframe(hdlc_ctx_t *ctx, uint8_t *buf,
                         const uint8_t *info, size_t info_len, int segmented);

/* Parse raw frame bytes into hdlc_frame_t. Returns 0 on success. */
int hdlc_parse_frame(const uint8_t *raw, size_t raw_len, hdlc_frame_t *frame);

/*
 * Send an I-frame with DLMS data (handles LLC prepend + segmented send).
 * The llc_and_pdu buffer should contain LLC header + DLMS PDU.
 * Returns 0 on success, -1 on error.
 */
int hdlc_send_data(hdlc_ctx_t *ctx, const uint8_t *llc_and_pdu, size_t len);

/*
 * Receive a complete DLMS response (handles segmented receive with RR acks).
 * Reassembled info (including LLC from first segment) written to ctx->reasm_buf.
 * Returns total info length, or -1 on error.
 */
int hdlc_recv_data(hdlc_ctx_t *ctx);

/*
 * Send SNRM and wait for UA. Parse negotiated parameters.
 * Returns 0 on success.
 */
int hdlc_connect(hdlc_ctx_t *ctx);

/*
 * Send DISC and wait for UA.
 * Returns 0 on success.
 */
int hdlc_disconnect(hdlc_ctx_t *ctx);

#endif /* HDLC_H */

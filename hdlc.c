#include "hdlc.h"
#include "crc16.h"
#include "transport.h"
#include "util.h"

#include <string.h>
#include <stdio.h>

/* ------------------------------------------------------------------ */
/* Internal helpers                                                     */
/* ------------------------------------------------------------------ */

/* Append 2-byte FCS (little-endian) to buffer at position pos. Returns new pos. */
static size_t append_fcs(uint8_t *buf, size_t start, size_t pos)
{
    uint16_t fcs = crc16_ccitt(buf + start, pos - start);
    buf[pos++] = (uint8_t)(fcs & 0xFF);
    buf[pos++] = (uint8_t)((fcs >> 8) & 0xFF);
    return pos;
}

/* Build format field (2 bytes). frame_len includes format through FCS (excl flags). */
static void set_format_field(uint8_t *buf, size_t frame_len, int segmented)
{
    uint16_t fmt = 0xA000 | (frame_len & 0x07FF);
    if (segmented) fmt |= 0x0800;
    buf[0] = (uint8_t)((fmt >> 8) & 0xFF);
    buf[1] = (uint8_t)(fmt & 0xFF);
}

/* Build I-frame control byte: RRR P SSS 0 */
static uint8_t iframe_ctrl(uint8_t recv_seq, uint8_t send_seq)
{
    return (uint8_t)(((recv_seq & 7) << 5) | 0x10 | ((send_seq & 7) << 1));
}

/* Build RR control byte: RRR P/F 0001 */
static uint8_t rr_ctrl(uint8_t recv_seq)
{
    return (uint8_t)(((recv_seq & 7) << 5) | 0x11);
}

/* ------------------------------------------------------------------ */
/* Frame builders                                                       */
/* ------------------------------------------------------------------ */

void hdlc_init(hdlc_ctx_t *ctx, int fd, int timeout_ms)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->fd = fd;
    ctx->timeout_ms = timeout_ms;
    ctx->max_info_send = HDLC_MAX_INFO_SIZE;
    ctx->max_info_recv = HDLC_MAX_INFO_SIZE;
}

size_t hdlc_build_snrm(uint8_t *buf)
{
    /*
     * SNRM with negotiation parameters (from MAP110 log):
     * 81 80 12 05 01 F8 06 01 F8 07 04 00000001 08 04 00000001
     * Max info send=248, recv=248, window send=1, recv=1
     */
    static const uint8_t snrm_info[] = {
        0x81, 0x80, 0x12,
        0x05, 0x01, 0xF8,                  /* max info field length transmit = 248 */
        0x06, 0x01, 0xF8,                  /* max info field length receive = 248 */
        0x07, 0x04, 0x00, 0x00, 0x00, 0x01, /* window size transmit = 1 */
        0x08, 0x04, 0x00, 0x00, 0x00, 0x01  /* window size receive = 1 */
    };

    size_t pos = 0;
    size_t hdr_start;
    /* Pre-compute frame length: fmt(2)+dst(1)+src(1)+ctrl(1)+HCS(2)+info+FCS(2) */
    size_t frame_len = 2 + 1 + 1 + 1 + 2 + sizeof(snrm_info) + 2;

    buf[pos++] = HDLC_FLAG;

    hdr_start = pos;
    /* Set format field FIRST so HCS covers correct bytes */
    set_format_field(buf + pos, frame_len, 0);
    pos += 2;
    buf[pos++] = HDLC_SERVER_BYTE;  /* dest = meter */
    buf[pos++] = HDLC_CLIENT_BYTE;  /* src = us */
    buf[pos++] = HDLC_CTRL_SNRM;

    /* HCS over header (format + dst + src + ctrl) */
    pos = append_fcs(buf, hdr_start, pos);

    /* Info field */
    memcpy(buf + pos, snrm_info, sizeof(snrm_info));
    pos += sizeof(snrm_info);

    /* FCS over entire frame (format through info) */
    pos = append_fcs(buf, hdr_start, pos);

    buf[pos++] = HDLC_FLAG;
    return pos;
}

size_t hdlc_build_disc(uint8_t *buf)
{
    size_t pos = 0;
    size_t hdr_start;
    /* No info field: fmt(2)+dst(1)+src(1)+ctrl(1)+FCS(2) = 7 */
    size_t frame_len = 2 + 1 + 1 + 1 + 2;

    buf[pos++] = HDLC_FLAG;
    hdr_start = pos;
    set_format_field(buf + pos, frame_len, 0);
    pos += 2;
    buf[pos++] = HDLC_SERVER_BYTE;
    buf[pos++] = HDLC_CLIENT_BYTE;
    buf[pos++] = HDLC_CTRL_DISC;

    /* No info field — single FCS covers header */
    pos = append_fcs(buf, hdr_start, pos);

    buf[pos++] = HDLC_FLAG;
    return pos;
}

size_t hdlc_build_rr(hdlc_ctx_t *ctx, uint8_t *buf)
{
    size_t pos = 0;
    size_t hdr_start;
    /* No info field: fmt(2)+dst(1)+src(1)+ctrl(1)+FCS(2) = 7 */
    size_t frame_len = 2 + 1 + 1 + 1 + 2;

    buf[pos++] = HDLC_FLAG;
    hdr_start = pos;
    set_format_field(buf + pos, frame_len, 0);
    pos += 2;
    buf[pos++] = HDLC_SERVER_BYTE;
    buf[pos++] = HDLC_CLIENT_BYTE;
    buf[pos++] = rr_ctrl(ctx->recv_seq);

    pos = append_fcs(buf, hdr_start, pos);

    buf[pos++] = HDLC_FLAG;
    return pos;
}

size_t hdlc_build_iframe(hdlc_ctx_t *ctx, uint8_t *buf,
                         const uint8_t *info, size_t info_len, int segmented)
{
    size_t pos = 0;
    size_t hdr_start;
    /* Pre-compute: fmt(2)+dst(1)+src(1)+ctrl(1)+HCS(2)+info+FCS(2) */
    size_t frame_len = 2 + 1 + 1 + 1 + 2 + info_len + 2;

    buf[pos++] = HDLC_FLAG;
    hdr_start = pos;
    /* Set format field FIRST so HCS covers correct bytes */
    set_format_field(buf + pos, frame_len, segmented);
    pos += 2;
    buf[pos++] = HDLC_SERVER_BYTE;
    buf[pos++] = HDLC_CLIENT_BYTE;
    buf[pos++] = iframe_ctrl(ctx->recv_seq, ctx->send_seq);

    /* HCS over header */
    pos = append_fcs(buf, hdr_start, pos);

    /* Info */
    memcpy(buf + pos, info, info_len);
    pos += info_len;

    /* FCS over entire frame */
    pos = append_fcs(buf, hdr_start, pos);

    buf[pos++] = HDLC_FLAG;

    ctx->send_seq = (ctx->send_seq + 1) & 7;
    return pos;
}

/* ------------------------------------------------------------------ */
/* Frame parser                                                         */
/* ------------------------------------------------------------------ */

int hdlc_parse_frame(const uint8_t *raw, size_t raw_len, hdlc_frame_t *frame)
{
    size_t inner_start, inner_len;
    uint16_t fmt;
    uint8_t ctrl;

    memset(frame, 0, sizeof(*frame));

    if (raw_len < 7 || raw[0] != HDLC_FLAG || raw[raw_len - 1] != HDLC_FLAG) {
        frame->valid = 0;
        return -1;
    }

    /* Strip flags */
    inner_start = 1;
    inner_len = raw_len - 2;

    /* Format field */
    fmt = (uint16_t)((raw[inner_start] << 8) | raw[inner_start + 1]);
    frame->segmented = (fmt & 0x0800) ? 1 : 0;

    /* Addresses */
    frame->dst_addr = (raw[inner_start + 2] >> 1) & 0x7F;
    frame->src_addr = (raw[inner_start + 3] >> 1) & 0x7F;

    /* Control */
    ctrl = raw[inner_start + 4];
    frame->control = ctrl;
    frame->poll_final = (ctrl >> 4) & 1;

    /* Determine frame type */
    if (ctrl == HDLC_CTRL_UA || ctrl == 0x63) {
        frame->type = HDLC_FRAME_UA;
    } else if (ctrl == HDLC_CTRL_SNRM) {
        frame->type = HDLC_FRAME_SNRM;
    } else if (ctrl == HDLC_CTRL_DISC) {
        frame->type = HDLC_FRAME_DISC;
    } else if ((ctrl & 0x01) == 0) {
        /* I-frame: bit 0 = 0 */
        frame->type = HDLC_FRAME_I;
        frame->recv_seq = (ctrl >> 5) & 7;
        frame->send_seq = (ctrl >> 1) & 7;
    } else if ((ctrl & 0x0F) == 0x01) {
        /* RR: xxxx 0001 */
        frame->type = HDLC_FRAME_RR;
        frame->recv_seq = (ctrl >> 5) & 7;
    } else {
        frame->type = HDLC_FRAME_UNKNOWN;
    }

    /* Check for info field (frame has HCS + info + FCS if long enough) */
    /* Header = format(2) + dst(1) + src(1) + ctrl(1) + HCS(2) = 7 bytes */
    if (inner_len > 7) {
        /* Verify HCS over header (first 5 bytes: format + dst + src + ctrl) */
        int hcs_ok = crc16_check(raw + inner_start, 7);

        /* Info field starts after HCS, ends before FCS (last 2 bytes) */
        size_t info_start = inner_start + 7;
        size_t info_end = inner_start + inner_len - 2;
        if (info_end > info_start) {
            frame->info_len = info_end - info_start;
            if (frame->info_len > sizeof(frame->info))
                frame->info_len = sizeof(frame->info);
            memcpy(frame->info, raw + info_start, frame->info_len);
        }

        /* Verify FCS over entire content */
        frame->valid = hcs_ok && crc16_check(raw + inner_start, inner_len);
    } else {
        /* No info field — single FCS covers header */
        frame->info_len = 0;
        frame->valid = crc16_check(raw + inner_start, inner_len);
    }

    return 0;
}

/* ------------------------------------------------------------------ */
/* High-level send/recv with segmentation                              */
/* ------------------------------------------------------------------ */

int hdlc_send_data(hdlc_ctx_t *ctx, const uint8_t *llc_and_pdu, size_t len)
{
    uint8_t frame_buf[HDLC_MAX_FRAME_SIZE];
    size_t frame_len;
    int max_info = ctx->max_info_send;
    size_t offset = 0;

    /* max_info_send is already the negotiated max info field length */
    if (max_info <= 0) max_info = HDLC_MAX_INFO_SIZE;

    while (offset < len) {
        size_t chunk = len - offset;
        int segmented = 0;

        if (chunk > (size_t)max_info) {
            chunk = (size_t)max_info;
            segmented = 1;
        }

        frame_len = hdlc_build_iframe(ctx, frame_buf,
                                      llc_and_pdu + offset, chunk, segmented);

        if (transport_write(ctx->fd, frame_buf, frame_len) < 0)
            return -1;

        offset += chunk;

        if (segmented) {
            /* Wait for RR from meter */
            uint8_t rx_buf[HDLC_MAX_FRAME_SIZE];
            hdlc_frame_t rx_frame;
            int n = transport_read_frame(ctx->fd, rx_buf, sizeof(rx_buf), ctx->timeout_ms);
            if (n < 0) {
                log_msg("hdlc_send_data: no RR received");
                return -1;
            }
            hdlc_parse_frame(rx_buf, (size_t)n, &rx_frame);
            if (rx_frame.type != HDLC_FRAME_RR || !rx_frame.valid) {
                log_msg("hdlc_send_data: expected RR, got type %d", rx_frame.type);
                return -1;
            }
            log_verbose("  RR received (seq=%d)", rx_frame.recv_seq);
        }
    }

    return 0;
}

int hdlc_recv_data(hdlc_ctx_t *ctx)
{
    uint8_t rx_buf[HDLC_MAX_FRAME_SIZE];
    uint8_t rr_buf[16];
    hdlc_frame_t frame;
    int n;
    size_t rr_len;

    ctx->reasm_len = 0;

    for (;;) {
        n = transport_read_frame(ctx->fd, rx_buf, sizeof(rx_buf), ctx->timeout_ms);
        if (n < 0) {
            log_msg("hdlc_recv_data: timeout waiting for response");
            return -1;
        }

        hdlc_parse_frame(rx_buf, (size_t)n, &frame);

        if (!frame.valid) {
            log_msg("hdlc_recv_data: FCS check failed, discarding");
            continue;
        }

        if (frame.type != HDLC_FRAME_I) {
            log_msg("hdlc_recv_data: unexpected frame type %d", frame.type);
            return -1;
        }

        /* Update our V(R) */
        ctx->recv_seq = (frame.send_seq + 1) & 7;

        /* Append info to reassembly buffer */
        if (ctx->reasm_len + frame.info_len > HDLC_REASM_BUF_SIZE) {
            log_msg("hdlc_recv_data: reassembly buffer overflow");
            return -1;
        }
        memcpy(ctx->reasm_buf + ctx->reasm_len, frame.info, frame.info_len);
        ctx->reasm_len += frame.info_len;

        log_verbose("  I-Frame received: send_seq=%d recv_seq=%d seg=%d info_len=%zu",
                    frame.send_seq, frame.recv_seq, frame.segmented, frame.info_len);

        if (!frame.segmented) {
            /* Final segment — done */
            break;
        }

        /* Send RR to request next segment */
        rr_len = hdlc_build_rr(ctx, rr_buf);
        if (transport_write(ctx->fd, rr_buf, rr_len) < 0)
            return -1;
    }

    return (int)ctx->reasm_len;
}

/* ------------------------------------------------------------------ */
/* Connect / Disconnect                                                 */
/* ------------------------------------------------------------------ */

int hdlc_connect(hdlc_ctx_t *ctx)
{
    uint8_t frame_buf[HDLC_MAX_FRAME_SIZE];
    uint8_t rx_buf[HDLC_MAX_FRAME_SIZE];
    hdlc_frame_t frame;
    size_t len;
    int n;

    /* Build and send SNRM */
    len = hdlc_build_snrm(frame_buf);
    log_verbose("Sending SNRM...");
    if (transport_write(ctx->fd, frame_buf, len) < 0)
        return -1;

    /* Wait for UA */
    n = transport_read_frame(ctx->fd, rx_buf, sizeof(rx_buf), ctx->timeout_ms);
    if (n < 0) {
        log_msg("hdlc_connect: no UA response");
        return -1;
    }

    hdlc_parse_frame(rx_buf, (size_t)n, &frame);
    if (frame.type != HDLC_FRAME_UA || !frame.valid) {
        log_msg("hdlc_connect: expected UA, got type %d (valid=%d)",
                frame.type, frame.valid);
        return -1;
    }

    /* Parse negotiated parameters from UA info field.
     * In the UA from the responder (meter):
     *   Tag 05 = meter's max transmit info = OUR max receive
     *   Tag 06 = meter's max receive info  = OUR max send
     */
    if (frame.info_len > 3) {
        const uint8_t *p = frame.info;
        const uint8_t *end = p + frame.info_len;
        /* Skip 81 80 xx header */
        if (p[0] == 0x81 && p[1] == 0x80) {
            p += 3; /* skip 81 80 <len> */
            while (p < end - 2) {
                uint8_t tag = *p++;
                uint8_t tlen = *p++;
                if (tag == 0x05 && tlen >= 1) {
                    /* Meter's transmit limit = our receive limit */
                    ctx->max_info_recv = p[tlen - 1];
                    if (tlen >= 2)
                        ctx->max_info_recv = (p[tlen - 2] << 8) | p[tlen - 1];
                } else if (tag == 0x06 && tlen >= 1) {
                    /* Meter's receive limit = our send limit */
                    ctx->max_info_send = p[tlen - 1];
                    if (tlen >= 2)
                        ctx->max_info_send = (p[tlen - 2] << 8) | p[tlen - 1];
                }
                p += tlen;
            }
        }
    }

    log_msg("HDLC connected: max_info_send=%d max_info_recv=%d",
            ctx->max_info_send, ctx->max_info_recv);

    /* Reset sequence numbers */
    ctx->send_seq = 0;
    ctx->recv_seq = 0;

    return 0;
}

int hdlc_disconnect(hdlc_ctx_t *ctx)
{
    uint8_t frame_buf[HDLC_MAX_FRAME_SIZE];
    uint8_t rx_buf[HDLC_MAX_FRAME_SIZE];
    hdlc_frame_t frame;
    size_t len;
    int n;

    len = hdlc_build_disc(frame_buf);
    log_verbose("Sending DISC...");
    if (transport_write(ctx->fd, frame_buf, len) < 0)
        return -1;

    n = transport_read_frame(ctx->fd, rx_buf, sizeof(rx_buf), ctx->timeout_ms);
    if (n < 0) {
        log_msg("hdlc_disconnect: no UA response (meter may be disconnected)");
        return -1;
    }

    hdlc_parse_frame(rx_buf, (size_t)n, &frame);
    if (frame.type == HDLC_FRAME_UA && frame.valid) {
        log_msg("HDLC disconnected");
        return 0;
    }

    log_msg("hdlc_disconnect: unexpected response type %d", frame.type);
    return -1;
}

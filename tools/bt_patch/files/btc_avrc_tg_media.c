/*
 * Tape Deck patch to ESP-IDF Bluedroid: AVRCP Target media information and a
 * BIP (Basic Imaging Profile) cover-art responder. See esp_avrc_tg_media.h.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "common/bt_target.h"
#include <string.h>
#include <stdio.h>
#include "stack/avrc_api.h"
#include "stack/avrc_defs.h"
#include "osi/allocator.h"
#include "osi/mutex.h"
#include "common/bt_trace.h"
#include "esp_avrc_tg_media.h"

#if (BTC_AV_INCLUDED == TRUE)

#if (OBEX_INCLUDED == TRUE)
#include "stack/obex_api.h"
#include "stack/btm_api.h"
#endif

/* in btc_avrc.c (patched) */
extern void btc_avrc_tg_send_meta_rsp(UINT8 label, UINT8 ctype, tAVRC_RESPONSE *rsp);

#define STR_MAX 120             /* keep a full GetElementAttributes reply inside one AV/C frame */
#define CA_PSM  0x1035          /* dynamic PSM for the cover-art OBEX server (odd, bit 8 clear) */

typedef struct {
    char    *str[5];            /* title, artist, album, genre */
    uint32_t track_no, track_total, duration_ms;
    uint8_t  status;
    uint32_t pos_ms;
    char     handle[8];
    UINT8   *img;   size_t img_len;   uint16_t w, h;
    UINT8   *thumb; size_t thumb_len;
} media_t;

static media_t    s_m;
static osi_mutex_t s_lock;
static bool       s_lock_ok;
static bool       s_ca_enabled;

static void lock(void)
{
    if (!s_lock_ok) { osi_mutex_new(&s_lock); s_lock_ok = true; }
    osi_mutex_lock(&s_lock, OSI_MUTEX_MAX_TIMEOUT);
}
static void unlock(void) { osi_mutex_unlock(&s_lock); }

static char *dup_str(const char *s)
{
    if (!s || !*s) return NULL;
    size_t n = strlen(s);
    if (n > STR_MAX) {
        n = STR_MAX;
        while (n && ((UINT8)s[n] & 0xC0) == 0x80) n--;    /* whole UTF-8 characters */
    }
    char *d = osi_malloc(n + 1);
    if (d) { memcpy(d, s, n); d[n] = 0; }
    return d;
}

/* ---- public API ------------------------------------------------------------------- */
void esp_avrc_tg_cover_art_enable(bool enable) { s_ca_enabled = enable; }

esp_err_t esp_avrc_tg_set_media_info(const esp_avrc_tg_media_info_t *info)
{
    if (!info) return ESP_ERR_INVALID_ARG;
    lock();
    for (int i = 0; i < 4; i++) { osi_free(s_m.str[i]); s_m.str[i] = NULL; }
    s_m.str[0] = dup_str(info->title);
    s_m.str[1] = dup_str(info->artist);
    s_m.str[2] = dup_str(info->album);
    s_m.str[3] = dup_str(info->genre);
    s_m.track_no = info->track_no;
    s_m.track_total = info->track_total;
    s_m.duration_ms = info->duration_ms;
    s_m.pos_ms = 0;
    unlock();
    return ESP_OK;
}

esp_err_t esp_avrc_tg_set_play_status(esp_avrc_playback_stat_t status, uint32_t pos_ms, uint32_t len_ms)
{
    lock();
    s_m.status = (uint8_t)status;
    s_m.pos_ms = pos_ms;
    if (len_ms) s_m.duration_ms = len_ms;
    unlock();
    return ESP_OK;
}

esp_err_t esp_avrc_tg_set_cover_art(const char *handle, const uint8_t *img, size_t img_len, uint16_t w, uint16_t h,
                                    const uint8_t *thumb, size_t thumb_len)
{
    UINT8 *ni = NULL, *nt = NULL;
    if (handle && img && img_len) {
        if (strlen(handle) != 7) return ESP_ERR_INVALID_ARG;
        ni = osi_malloc(img_len);
        if (!ni) return ESP_ERR_NO_MEM;
        memcpy(ni, img, img_len);
        if (thumb && thumb_len) {
            nt = osi_malloc(thumb_len);
            if (!nt) { osi_free(ni); return ESP_ERR_NO_MEM; }
            memcpy(nt, thumb, thumb_len);
        }
    }
    lock();
    osi_free(s_m.img);
    osi_free(s_m.thumb);
    s_m.img = ni;   s_m.img_len = ni ? img_len : 0;  s_m.w = w; s_m.h = h;
    s_m.thumb = nt; s_m.thumb_len = nt ? thumb_len : 0;
    if (ni) memcpy(s_m.handle, handle, 8);
    else s_m.handle[0] = 0;
    unlock();
    return ESP_OK;
}

/* ---- AVRCP vendor-dependent commands ------------------------------------------------ */
static void attr_str(tAVRC_ATTR_ENTRY *e, UINT32 id, const char *s)
{
    e->attr_id = id;
    e->name.charset_id = AVRC_CHARSET_ID_UTF8;
    e->name.str_len = s ? (UINT16)strlen(s) : 0;
    e->name.p_str = (UINT8 *)s;
}

/* returns TRUE if the PDU was answered */
BOOLEAN btc_avrc_tg_media_handle(tAVRC_COMMAND *cmd, UINT8 ctype, UINT8 label)
{
    tAVRC_RESPONSE rsp;
    memset(&rsp, 0, sizeof rsp);

    switch (cmd->pdu) {
    case AVRC_PDU_INFORM_DISPLAY_CHARSET:
        rsp.inform_charset.pdu = AVRC_PDU_INFORM_DISPLAY_CHARSET;
        rsp.inform_charset.opcode = AVRC_OP_VENDOR;
        rsp.inform_charset.status = AVRC_STS_NO_ERROR;
        btc_avrc_tg_send_meta_rsp(label, ctype, &rsp);
        return TRUE;

    case AVRC_PDU_GET_PLAY_STATUS:
        lock();
        rsp.get_play_status.pdu = AVRC_PDU_GET_PLAY_STATUS;
        rsp.get_play_status.opcode = AVRC_OP_VENDOR;
        rsp.get_play_status.status = AVRC_STS_NO_ERROR;
        rsp.get_play_status.song_len = s_m.duration_ms ? s_m.duration_ms : 0xFFFFFFFF;
        rsp.get_play_status.song_pos = s_m.duration_ms ? s_m.pos_ms : 0xFFFFFFFF;
        rsp.get_play_status.play_status = s_m.status;
        unlock();
        btc_avrc_tg_send_meta_rsp(label, ctype, &rsp);
        return TRUE;

    case AVRC_PDU_GET_ELEMENT_ATTR: {
        char num[3][12];
        tAVRC_ATTR_ENTRY attrs[AVRC_MAX_NUM_MEDIA_ATTR_ID];
        UINT8 n = 0;
        lock();
        snprintf(num[0], sizeof num[0], "%u", (unsigned)s_m.track_no);
        snprintf(num[1], sizeof num[1], "%u", (unsigned)s_m.track_total);
        snprintf(num[2], sizeof num[2], "%u", (unsigned)s_m.duration_ms);
        /* num_attr 0 means "all of them" */
        UINT32 want[AVRC_MAX_NUM_MEDIA_ATTR_ID];
        UINT8 nwant = cmd->get_elem_attrs.num_attr;
        if (nwant == 0 || nwant > AVRC_MAX_NUM_MEDIA_ATTR_ID) {
            nwant = AVRC_MAX_NUM_MEDIA_ATTR_ID;
            for (UINT8 i = 0; i < nwant; i++) want[i] = i + 1;
        } else {
            memcpy(want, cmd->get_elem_attrs.attrs, nwant * sizeof(UINT32));
        }
        for (UINT8 i = 0; i < nwant && n < AVRC_MAX_NUM_MEDIA_ATTR_ID; i++) {
            switch (want[i]) {
            case AVRC_MEDIA_ATTR_ID_TITLE:        attr_str(&attrs[n++], want[i], s_m.str[0]); break;
            case AVRC_MEDIA_ATTR_ID_ARTIST:       attr_str(&attrs[n++], want[i], s_m.str[1]); break;
            case AVRC_MEDIA_ATTR_ID_ALBUM:        attr_str(&attrs[n++], want[i], s_m.str[2]); break;
            case AVRC_MEDIA_ATTR_ID_GENRE:        attr_str(&attrs[n++], want[i], s_m.str[3]); break;
            case AVRC_MEDIA_ATTR_ID_TRACK_NUM:    if (s_m.track_no) attr_str(&attrs[n++], want[i], num[0]); break;
            case AVRC_MEDIA_ATTR_ID_NUM_TRACKS:   if (s_m.track_total) attr_str(&attrs[n++], want[i], num[1]); break;
            case AVRC_MEDIA_ATTR_ID_PLAYING_TIME: if (s_m.duration_ms) attr_str(&attrs[n++], want[i], num[2]); break;
            case AVRC_MEDIA_ATTR_ID_COVER_ART:    if (s_m.handle[0]) attr_str(&attrs[n++], want[i], s_m.handle); break;
            default: break;
            }
        }
        rsp.get_elem_attrs.pdu = AVRC_PDU_GET_ELEMENT_ATTR;
        rsp.get_elem_attrs.opcode = AVRC_OP_VENDOR;
        rsp.get_elem_attrs.status = AVRC_STS_NO_ERROR;
        rsp.get_elem_attrs.num_attr = n;
        rsp.get_elem_attrs.p_attrs = attrs;
        btc_avrc_tg_send_meta_rsp(label, ctype, &rsp);       /* builds the packet: strings copied */
        unlock();
        return TRUE;
    }
    default:
        return FALSE;
    }
}

/* ---- BIP responder ------------------------------------------------------------------- */
#if (OBEX_INCLUDED == TRUE)

static const UINT8 BIP_UUID[16] = { 0x71, 0x63, 0xDD, 0x54, 0x4A, 0x7E, 0x11, 0xE2,
                                    0xB4, 0x7C, 0x00, 0x50, 0xC2, 0x49, 0x00, 0x48 };
#define HDR_IMG_HANDLE     0x30
#define HDR_IMG_DESCRIPTOR 0x71
#define CONN_ID            0x00000001

typedef enum { X_NONE, X_THUMB, X_IMAGE, X_PROPS } xfer_kind_t;

typedef struct {
    UINT16  handle;            /* OBEX connection handle, 0 = none */
    UINT16  peer_mtu, our_mtu, max_pkt;
    BOOLEAN connected;         /* OBEX CONNECT done */
    /* GET in progress */
    UINT8  *data;  size_t len, off;
    BOOLEAN first;
} bip_t;

static bip_t   s_bip;
static UINT16  s_svr;
static BOOLEAN s_svr_ok;

static void xfer_free(void)
{
    osi_free(s_bip.data);
    s_bip.data = NULL;
    s_bip.len = s_bip.off = 0;
}

static void send_simple(UINT8 opcode, UINT8 code)
{
    tOBEX_PARSE_INFO info = { .opcode = opcode, .response_code = code | OBEX_FINAL_BIT_MASK };
    BT_HDR *pkt = NULL;
    if (OBEX_BuildResponse(&info, 16, &pkt) == OBEX_SUCCESS) OBEX_SendPacket(s_bip.handle, pkt);
}

static UINT16 pkt_cap(void)
{
    UINT16 cap = s_bip.peer_mtu;
    if (s_bip.max_pkt && s_bip.max_pkt < cap) cap = s_bip.max_pkt;
    if (cap < OBEX_PACKET_LENGTH_MIN) cap = OBEX_PACKET_LENGTH_MIN;
    return cap;
}

/* sends the next part of the current object */
static void send_next(void)
{
    UINT16 cap = pkt_cap();
    tOBEX_PARSE_INFO info = { .opcode = OBEX_OPCODE_GET_FINAL };
    size_t left = s_bip.len - s_bip.off;
    size_t room = cap - 3 /* response */ - 3 /* body header */ - (s_bip.first ? 5 : 0) /* length */;
    BOOLEAN last = left <= room;
    size_t chunk = last ? left : room;
    info.response_code = (last ? OBEX_RESPONSE_CODE_OK : OBEX_RESPONSE_CODE_CONTINUE) | OBEX_FINAL_BIT_MASK;
    BT_HDR *pkt = NULL;
    if (OBEX_BuildResponse(&info, cap, &pkt) != OBEX_SUCCESS) { xfer_free(); return; }
    if (s_bip.first) {
        UINT8 l[4] = { (UINT8)(s_bip.len >> 24), (UINT8)(s_bip.len >> 16), (UINT8)(s_bip.len >> 8), (UINT8)s_bip.len };
        OBEX_AppendHeaderRaw(pkt, OBEX_HEADER_ID_LENGTH, l, 4);
        s_bip.first = FALSE;
    }
    OBEX_AppendHeaderRaw(pkt, last ? OBEX_HEADER_ID_END_OF_BODY : OBEX_HEADER_ID_BODY,
                         chunk ? s_bip.data + s_bip.off : NULL, (UINT16)chunk);
    s_bip.off += chunk;
    OBEX_SendPacket(s_bip.handle, pkt);
    if (last) xfer_free();
}

static BOOLEAN handle_matches(const UINT8 *h, UINT16 len)
{
    /* Img-Handle is a null-terminated UTF-16BE string: 7 digits */
    if (!s_m.handle[0] || len < 14) return FALSE;
    for (int i = 0; i < 7; i++)
        if (h[i * 2] != 0 || h[i * 2 + 1] != (UINT8)s_m.handle[i]) return FALSE;
    return TRUE;
}

static void start_get(BT_HDR *pkt, tOBEX_PARSE_INFO *info)
{
    xfer_kind_t kind = X_NONE;
    BOOLEAN handle_ok = FALSE;
    UINT8 *hdr;
    while ((hdr = OBEX_GetNextHeader(pkt, info)) != NULL) {
        UINT8 id = hdr[0];
        if ((id & OBEX_HEADER_ID_U2B_MASK) <= OBEX_HEADER_ID_U2B_TYPE2) {
            UINT16 l = (UINT16)((hdr[1] << 8) | hdr[2]);
            if (l < 3) continue;
            const UINT8 *v = hdr + 3;
            UINT16 vl = l - 3;
            if (id == OBEX_HEADER_ID_TYPE) {
                if (vl >= 12 && !memcmp(v, "x-bt/img-thm", 12)) kind = X_THUMB;
                else if (vl >= 12 && !memcmp(v, "x-bt/img-img", 12)) kind = X_IMAGE;
                else if (vl >= 19 && !memcmp(v, "x-bt/img-properties", 19)) kind = X_PROPS;
            } else if (id == HDR_IMG_HANDLE) {
                lock();
                handle_ok = handle_matches(v, vl);
                unlock();
            }
            /* HDR_IMG_DESCRIPTOR: we only offer the native image, so any request gets it */
        }
    }
    if (kind == X_NONE) { send_simple(OBEX_OPCODE_GET_FINAL, OBEX_RESPONSE_CODE_BAD_REQUEST); return; }
    if (!handle_ok) { send_simple(OBEX_OPCODE_GET_FINAL, OBEX_RESPONSE_CODE_NOT_FOUND); return; }

    xfer_free();
    lock();
    if (kind == X_PROPS) {
        char xml[320];
        int n = snprintf(xml, sizeof xml,
                         "<image-properties version=\"1.0\" handle=\"%s\">\n"
                         "<native encoding=\"JPEG\" pixel=\"%u*%u\" size=\"%u\"/>\n"
                         "</image-properties>\n",
                         s_m.handle, s_m.w, s_m.h, (unsigned)s_m.img_len);
        s_bip.data = osi_malloc((size_t)n);
        if (s_bip.data) { memcpy(s_bip.data, xml, (size_t)n); s_bip.len = (size_t)n; }
    } else {
        const UINT8 *src = s_m.img;
        size_t len = s_m.img_len;
        if (kind == X_THUMB && s_m.thumb) { src = s_m.thumb; len = s_m.thumb_len; }
        s_bip.data = osi_malloc(len);         /* our own copy: the track may change meanwhile */
        if (s_bip.data) { memcpy(s_bip.data, src, len); s_bip.len = len; }
    }
    unlock();
    if (!s_bip.data) { send_simple(OBEX_OPCODE_GET_FINAL, OBEX_RESPONSE_CODE_INTERNAL_SERVER_ERROR); return; }
    s_bip.off = 0;
    s_bip.first = (kind == X_IMAGE);          /* GetImage carries a Length header */
    send_next();
}

static void on_connect(BT_HDR *pkt, tOBEX_PARSE_INFO *info)
{
    BOOLEAN target_ok = FALSE;
    UINT8 *hdr;
    while ((hdr = OBEX_GetNextHeader(pkt, info)) != NULL) {
        if (hdr[0] == OBEX_HEADER_ID_TARGET) {
            UINT16 l = (UINT16)((hdr[1] << 8) | hdr[2]);
            target_ok = l == 3 + 16 && !memcmp(hdr + 3, BIP_UUID, 16);
        }
    }
    s_bip.max_pkt = info->max_packet_length;
    tOBEX_PARSE_INFO rsp = { .opcode = OBEX_OPCODE_CONNECT, .obex_version_number = OBEX_VERSION_NUMBER,
                             .flags = 0, .max_packet_length = s_bip.our_mtu };
    rsp.response_code = (target_ok ? OBEX_RESPONSE_CODE_OK : OBEX_RESPONSE_CODE_NOT_ACCEPTABLE) | OBEX_FINAL_BIT_MASK;
    BT_HDR *out = NULL;
    if (OBEX_BuildResponse(&rsp, 64, &out) != OBEX_SUCCESS) return;
    if (target_ok) {
        UINT8 cid[4] = { 0, 0, 0, CONN_ID };
        OBEX_AppendHeaderRaw(out, OBEX_HEADER_ID_CONNECTION_ID, cid, 4);
        OBEX_AppendHeaderRaw(out, OBEX_HEADER_ID_WHO, BIP_UUID, 16);
    }
    OBEX_SendPacket(s_bip.handle, out);
    s_bip.connected = target_ok;
}

static void obex_cb(UINT16 handle, UINT8 event, tOBEX_MSG *msg)
{
    switch (event) {
    case OBEX_CONN_INCOME_EVT:
        if (s_bip.handle && s_bip.handle != handle) {   /* one image client at a time */
            OBEX_RemoveConn(handle);
            break;
        }
        memset(&s_bip, 0, sizeof s_bip);
        s_bip.handle = handle;
        s_bip.peer_mtu = msg->conn_income.peer_mtu;
        s_bip.our_mtu = msg->conn_income.our_mtu;
        BTC_TRACE_API("BIP: cover-art client connected, mtu %u/%u", s_bip.peer_mtu, s_bip.our_mtu);
        break;
    case OBEX_MTU_CHANGE_EVT:
        if (handle == s_bip.handle) { s_bip.peer_mtu = msg->mtu_change.peer_mtu; s_bip.our_mtu = msg->mtu_change.our_mtu; }
        break;
    case OBEX_DISCONNECT_EVT:
        if (handle == s_bip.handle) { xfer_free(); memset(&s_bip, 0, sizeof s_bip); }
        break;
    case OBEX_DATA_EVT: {
        BT_HDR *pkt = msg->data.pkt;
        tOBEX_PARSE_INFO info = { 0 };
        if (handle != s_bip.handle || OBEX_ParseRequest(pkt, &info) != OBEX_SUCCESS) { osi_free(pkt); break; }
        switch (info.opcode) {
        case OBEX_OPCODE_CONNECT:    on_connect(pkt, &info); break;
        case OBEX_OPCODE_DISCONNECT: xfer_free(); s_bip.connected = FALSE; send_simple(info.opcode, OBEX_RESPONSE_CODE_OK); break;
        case OBEX_OPCODE_ABORT:      xfer_free(); send_simple(info.opcode, OBEX_RESPONSE_CODE_OK); break;
        case OBEX_OPCODE_GET:
        case OBEX_OPCODE_GET_FINAL:
            if (!s_bip.connected) { send_simple(info.opcode, OBEX_RESPONSE_CODE_SERVICE_UNAVAILABLE); break; }
            if (s_bip.data) send_next();                         /* continuation of the object */
            else if (info.opcode == OBEX_OPCODE_GET_FINAL) start_get(pkt, &info);
            else send_simple(info.opcode, OBEX_RESPONSE_CODE_CONTINUE);   /* request spans packets */
            break;
        default:
            send_simple(info.opcode, OBEX_RESPONSE_CODE_NOT_IMPLEMENTED);
            break;
        }
        osi_free(pkt);
        break;
    }
    default:
        break;
    }
}

/* Called from AVRC_AddRecord (stack context) while building the Target SDP record.
 * Returns the PSM to advertise, or 0 for no cover art. */
UINT16 avrc_tg_cover_art_psm(void)
{
    if (!s_ca_enabled) return 0;
    if (!s_svr_ok) {
        tOBEX_SVR_INFO svr = { .tl = OBEX_OVER_L2CAP };
        svr.l2cap.psm = CA_PSM;
        svr.l2cap.sec_mask = BTM_SEC_IN_AUTHENTICATE | BTM_SEC_IN_ENCRYPT;     /* only for a paired speaker */
        svr.l2cap.pref_mtu = 0;                     /* L2CAP_MTU_SIZE */
        if (OBEX_RegisterServer(&svr, obex_cb, &s_svr) != OBEX_SUCCESS) {
            BTC_TRACE_ERROR("BIP: OBEX server registration failed");
            return 0;
        }
        s_svr_ok = TRUE;
    }
    return CA_PSM;
}

#else
UINT16 avrc_tg_cover_art_psm(void) { return 0; }
#endif /* OBEX_INCLUDED */

#endif /* BTC_AV_INCLUDED */

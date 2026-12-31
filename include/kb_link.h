/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Dual 160x68 nice!view format, wire-compatible with Velvet Studio (studio.html / device.js). */
#define KBL_SCREEN_W 160u
#define KBL_SCREEN_H 68u
#define KBL_SCREEN_BYTES 1360u /* 160 * 68 / 8 */
#define KBL_ART_W 96u
#define KBL_ART_H 68u
#define KBL_FRAME_BYTES 816u /* 96 * 68 / 8 */
#define KBL_HEADER_BYTES 16u
#define KBL_MAX_FRAMES 4u
#define KBL_THEME_MAX_BYTES (KBL_HEADER_BYTES + KBL_MAX_FRAMES * KBL_FRAME_BYTES)
#define KBL_THEME_MAGIC 0x4B424C31u /* "KBL1" */

#ifdef CONFIG_ZMK_KB_LINK_KEY_COUNT
#define KBL_KEYS ((unsigned)CONFIG_ZMK_KB_LINK_KEY_COUNT)
#else
#define KBL_KEYS 64u
#endif

#define KBL_DAYS 14u
#define KBL_STATS_HEADER_BYTES 60u
#define KBL_STATS_ROW_BYTES (12u + KBL_KEYS * 4u)
#define KBL_STATS_MAX_BYTES (KBL_STATS_ROW_BYTES > KBL_STATS_HEADER_BYTES ? KBL_STATS_ROW_BYTES : KBL_STATS_HEADER_BYTES)

#define KBL_VT_HEADER 11u
#define KBL_VT_CHUNK 40u
#define KBL_VLINK_SIZE 20u

enum kbl_vt_op {
    KBL_VT_INFO = 0,
    KBL_VT_BEGIN = 1,
    KBL_VT_DATA = 2,
    KBL_VT_CHECK = 3,
    KBL_VT_COMMIT = 4,
    KBL_VT_APPLY = 5,
    KBL_VT_PICK = 6,
};

enum kbl_vt_err {
    KBL_VT_OK = 0,
    KBL_VT_INVALID = 1,
    KBL_VT_SEQ = 2,
    KBL_VT_CRC = 3,
    KBL_VT_STORAGE = 4,
    KBL_VT_TIMEOUT = 5,
    KBL_VT_SETTING = 7,
    KBL_VT_MISSING = 9,
};

struct kbl_vlink_rx {
    uint8_t next, size, buf[KBL_VT_HEADER + KBL_VT_CHUNK];
};

static inline uint32_t kbl_crc32(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
    }
    return ~crc;
}

static inline int kbl_vlink_feed(struct kbl_vlink_rx *rx, const void *src, size_t len) {
    const uint8_t *p = (const uint8_t *)src;
    if (len < 2u || len > KBL_VLINK_SIZE) return -1;
    uint8_t hdr = p[0], seq = hdr & 0x3Fu;
    bool first = (hdr & 0x80u) != 0, last = (hdr & 0x40u) != 0;
    size_t pay = len - 1u;
    if (first) {
        if (seq != 0) return -1;
        rx->size = 0;
        rx->next = 0;
    } else if (!rx->size || seq != rx->next) {
        rx->size = 0;
        return -1;
    }
    if (rx->size + pay > sizeof(rx->buf)) {
        rx->size = 0;
        return -1;
    }
    memcpy(rx->buf + rx->size, p + 1, pay);
    rx->size += (uint8_t)pay;
    rx->next = seq + 1u;
    if (!last) return 0;
    int n = rx->size;
    rx->size = 0;
    if (n < (int)KBL_VT_HEADER || rx->buf[0] != 'V' || rx->buf[1] != 'T' || rx->buf[2] != 1u ||
        rx->buf[3] > KBL_VT_PICK) {
        return -1;
    }
    return n;
}

static inline bool kbl_clock_ok(uint16_t day, uint32_t seconds) {
    return day >= 19000u && day < 47000u && seconds < 86400u;
}

struct kbl_theme_data {
    bool valid;
    uint32_t crc;
    uint8_t header[KBL_HEADER_BYTES];
    uint8_t frames[KBL_MAX_FRAMES][KBL_FRAME_BYTES];
};

struct kbl_status_msg {
    uint8_t version;
    uint8_t theme;
    uint8_t layer;
    uint8_t wpm;
    uint8_t output_usb;
    uint8_t ble_profile;
    uint8_t left_bat;
    uint8_t right_bat;
    char layer_name[12];
};

void kb_link_phone_open(uint32_t held_ms);
void kb_link_theme_call(const uint8_t *req, size_t len, uint8_t out[KBL_VLINK_SIZE]);
unsigned kb_link_usage_call(const uint8_t *req, uint8_t *out);
bool kb_link_theme_ready(void);
bool kb_link_theme_copy(struct kbl_theme_data *dst);
int32_t kb_link_theme_selected(void);
int kb_link_theme_set_selected(int32_t theme);
void kb_link_screen_refresh(void);
void kb_link_screen_apply_remote_status(const struct kbl_status_msg *msg);

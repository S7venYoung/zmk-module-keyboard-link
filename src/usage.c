/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/byteorder.h>
#if IS_ENABLED(CONFIG_HWINFO)
#include <zephyr/drivers/hwinfo.h>
#endif
#include <zmk/battery.h>
#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/events/battery_state_changed.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/keymap.h>
#include <zmk/usb.h>
#include "kb_link.h"

#ifndef KB_LINK_FW_REV
#define KB_LINK_FW_REV "kbl00001"
#endif

struct kbl_day_bucket {
    uint16_t day;
    uint16_t estimated;
    uint32_t count[KBL_KEYS];
};

struct kbl_power_track {
    bool seen;
    uint8_t level;
    uint8_t start_level;
    uint32_t first_ms;
};

static K_MUTEX_DEFINE(usage_mutex);
static struct kbl_day_bucket days[KBL_DAYS];
static uint32_t pending_counts[KBL_KEYS];
static uint16_t synced_day;
static uint32_t synced_sec;
static uint32_t synced_uptime_ms;
static bool clock_synced;
static uint32_t dirty_mask;
static uint32_t unsaved_presses;
static struct kbl_power_track power[2];

static uint32_t source_id(void) {
    static uint32_t cached;
    if (cached) return cached;
#if IS_ENABLED(CONFIG_HWINFO)
    uint8_t raw[8] = {0};
    ssize_t n = hwinfo_get_device_id(raw, sizeof(raw));
    if (n > 0) cached = kbl_crc32(raw, (size_t)n);
#endif
    if (!cached) cached = 0x4B420001u;
    return cached;
}

static uint16_t current_day_locked(void) {
    if (!clock_synced) return 0;
    uint32_t elapsed_s = (k_uptime_get_32() - synced_uptime_ms) / 1000u;
    uint32_t total_s = synced_sec + elapsed_s;
    return (uint16_t)(synced_day + total_s / 86400u);
}

static struct kbl_day_bucket *bucket_locked(uint16_t day) {
    struct kbl_day_bucket *b = &days[day % KBL_DAYS];
    if (b->day != day) {
        memset(b, 0, sizeof(*b));
        b->day = day;
    }
    return b;
}

static void merge_pending_locked(uint16_t day, bool estimated) {
    struct kbl_day_bucket *b = NULL;
    for (unsigned k = 0; k < KBL_KEYS; k++) {
        if (!pending_counts[k]) continue;
        if (!b) b = bucket_locked(day);
        uint32_t add = pending_counts[k];
        b->count[k] = add > UINT32_MAX - b->count[k] ? UINT32_MAX : b->count[k] + add;
        if (estimated) b->estimated = 1;
        pending_counts[k] = 0;
        dirty_mask |= 1u << (day % KBL_DAYS);
    }
}

static void save_work_handler(struct k_work *work) {
    ARG_UNUSED(work);
    for (unsigned i = 0; i < KBL_DAYS; i++) {
        struct kbl_day_bucket copy;
        k_mutex_lock(&usage_mutex, K_FOREVER);
        bool save = (dirty_mask & (1u << i)) != 0;
        if (save) {
            copy = days[i];
            dirty_mask &= ~(1u << i);
        }
        k_mutex_unlock(&usage_mutex);
        if (!save || !copy.day) continue;
        char key[20];
        snprintf(key, sizeof(key), "kbl_usage/d%u", i);
        (void)settings_save_one(key, &copy, sizeof(copy));
    }
}
static K_WORK_DELAYABLE_DEFINE(save_work, save_work_handler);

static int usage_settings_set(const char *name, size_t len, settings_read_cb read_cb,
                              void *cb_arg) {
    if (name[0] != 'd') return 0;
    unsigned idx = 0;
    for (const char *p = name + 1; *p; p++) {
        if (*p < '0' || *p > '9') return 0;
        idx = idx * 10u + (unsigned)(*p - '0');
    }
    if (idx >= KBL_DAYS || len != sizeof(struct kbl_day_bucket)) return 0;
    struct kbl_day_bucket tmp;
    int rc = read_cb(cb_arg, &tmp, sizeof(tmp));
    if (rc != (int)sizeof(tmp)) return -EIO;
    k_mutex_lock(&usage_mutex, K_FOREVER);
    days[idx] = tmp;
    k_mutex_unlock(&usage_mutex);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(kbl_usage, "kbl_usage", NULL, usage_settings_set, NULL, NULL);

static int on_position(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);
    if (!ev || !ev->state || ev->position >= KBL_KEYS) return ZMK_EV_EVENT_BUBBLE;
    k_mutex_lock(&usage_mutex, K_FOREVER);
    if (clock_synced) {
        uint16_t d = current_day_locked();
        struct kbl_day_bucket *b = bucket_locked(d);
        if (b->count[ev->position] < UINT32_MAX) b->count[ev->position]++;
        dirty_mask |= 1u << (d % KBL_DAYS);
        if (++unsaved_presses >= 80u) {
            unsaved_presses = 0;
            k_work_reschedule(&save_work, K_NO_WAIT);
        } else {
            k_work_reschedule(&save_work, K_SECONDS(60));
        }
    } else if (pending_counts[ev->position] < UINT32_MAX) {
        pending_counts[ev->position]++;
    }
    k_mutex_unlock(&usage_mutex);
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(kb_link_usage_keys, on_position);
ZMK_SUBSCRIPTION(kb_link_usage_keys, zmk_position_state_changed);

static void record_bat(unsigned side, uint8_t level) {
    k_mutex_lock(&usage_mutex, K_FOREVER);
    struct kbl_power_track *p = &power[side];
    if (!p->seen || level > p->start_level) {
        p->start_level = level;
        p->first_ms = k_uptime_get_32();
        p->seen = true;
    }
    p->level = level;
    k_mutex_unlock(&usage_mutex);
}

static int on_central_battery(const zmk_event_t *eh) {
    const struct zmk_battery_state_changed *ev = as_zmk_battery_state_changed(eh);
    if (ev) record_bat(0, ev->state_of_charge);
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(kb_link_usage_lbat, on_central_battery);
ZMK_SUBSCRIPTION(kb_link_usage_lbat, zmk_battery_state_changed);

#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)
static int on_peripheral_battery(const zmk_event_t *eh) {
    const struct zmk_peripheral_battery_state_changed *ev =
        as_zmk_peripheral_battery_state_changed(eh);
    if (ev && ev->source == 0) record_bat(1, ev->state_of_charge);
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(kb_link_usage_rbat, on_peripheral_battery);
ZMK_SUBSCRIPTION(kb_link_usage_rbat, zmk_peripheral_battery_state_changed);
#endif

static bool kbl_ci_eq(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (ca != cb) return false;
    }
    return *a == *b;
}
static bool kbl_ci_has(const char *s, const char *sub) {
    size_t sl = strlen(sub);
    if (!sl) return true;
    for (; *s; s++) {
        size_t i = 0;
        for (; i < sl && s[i]; i++) {
            char ca = (s[i] >= 'A' && s[i] <= 'Z') ? (char)(s[i] + 32) : s[i];
            char cb = (sub[i] >= 'A' && sub[i] <= 'Z') ? (char)(sub[i] + 32) : sub[i];
            if (ca != cb) break;
        }
        if (i == sl) return true;
    }
    return false;
}
static void encode_binding(uint32_t pos, uint8_t dst[4]) {
    memset(dst, 0, 4);
    const struct zmk_behavior_binding *b = zmk_keymap_get_layer_binding_at_idx(0, pos);
    if (!b || !b->behavior_dev) return;
    const char *n = b->behavior_dev;
    uint8_t kind = 0, mods = 0;
    uint16_t usage = 0;
    uint8_t p2_page = (uint8_t)((b->param2 >> 16) & 0xFFu);
    if (kbl_ci_eq(n, "key_press") || kbl_ci_eq(n, "kp")) {
        uint8_t page = (uint8_t)((b->param1 >> 16) & 0xFFu);
        kind = (page == 0x0Cu) ? 9u : 1u;
        mods = (uint8_t)((b->param1 >> 24) & 0xFFu);
        usage = (uint16_t)(b->param1 & 0xFFFFu);
    } else if (kbl_ci_eq(n, "mt") || kbl_ci_eq(n, "lt") || kbl_ci_eq(n, "ltq") ||
               kbl_ci_has(n, "mod_tap") || kbl_ci_has(n, "layer_tap") ||
               (b->param2 != 0u && (p2_page == 0x07u || p2_page == 0x0Cu))) {
        if (b->param2) {
            kind = (p2_page == 0x0Cu) ? 9u : 1u;
            mods = (uint8_t)((b->param2 >> 24) & 0xFFu);
            usage = (uint16_t)(b->param2 & 0xFFFFu);
        } else {
            kind = 2u;
            usage = (uint16_t)(b->param1 & 0xFFFFu);
        }
    } else if (kbl_ci_eq(n, "mo") || kbl_ci_eq(n, "to") || kbl_ci_eq(n, "tog") ||
               kbl_ci_eq(n, "sl") || kbl_ci_has(n, "layer")) {
        kind = 2u;
        usage = (uint16_t)(b->param1 & 0xFFFFu);
    } else if (kbl_ci_eq(n, "bt") || kbl_ci_has(n, "bluetooth")) {
        kind = 3u;
        mods = (uint8_t)(b->param1 & 0xFFu);
        usage = (uint16_t)(b->param2 & 0xFFFFu);
    } else if (kbl_ci_eq(n, "trans") || kbl_ci_has(n, "transparent")) {
        kind = 4u;
    } else if (kbl_ci_eq(n, "none")) {
        kind = 5u;
    } else if (kbl_ci_has(n, "rgb") || kbl_ci_eq(n, "bl")) {
        kind = 6u;
    } else if (kbl_ci_has(n, "mkp") || kbl_ci_has(n, "mmv") || kbl_ci_has(n, "msc") || kbl_ci_has(n, "mouse")) {
        kind = 7u;
        usage = (uint16_t)(b->param1 & 0xFFFFu);
    } else if (kbl_ci_has(n, "soft_off") || kbl_ci_has(n, "reset") || kbl_ci_has(n, "boot")) {
        kind = 8u;
    } else if (kbl_ci_has(n, "tap_dance") || kbl_ci_has(n, "tapdance") || kbl_ci_has(n, "rtd")) {
        kind = 10u;
        usage = (uint16_t)(b->param1 & 0xFFFFu);
    } else if (kbl_ci_has(n, "macro") || kbl_ci_has(n, "rmac")) {
        kind = 11u;
        usage = (uint16_t)(b->param1 & 0xFFFFu);
    }
    dst[0] = kind;
    dst[1] = mods;
    sys_put_le16(usage, dst + 2);
}

unsigned kb_link_usage_call(const uint8_t *req, uint8_t *out) {
    uint16_t index = sys_get_le16(req + 1);
    uint16_t today = sys_get_le16(req + 3);
    uint32_t seconds = sys_get_le32(req + 5);
    uint32_t now_ms = k_uptime_get_32();

    if (index == 65534u) {
        out[0] = 1u;
        sys_put_le16(index, out + 1);
        out[3] = 0u;
        sys_put_le32(source_id(), out + 4);
        sys_put_le16(0u, out + 8);
        sys_put_le16((uint16_t)KBL_KEYS, out + 10);
        for (unsigned k = 0; k < KBL_KEYS; k++) {
            encode_binding(k, out + 12u + k * 4u);
        }
        return KBL_STATS_ROW_BYTES;
    }

    uint8_t cbat = zmk_battery_state_of_charge();
    if (cbat <= 100u) record_bat(0, cbat);

    k_mutex_lock(&usage_mutex, K_FOREVER);
    bool was_synced = clock_synced;
    synced_day = today;
    synced_sec = seconds;
    synced_uptime_ms = now_ms;
    clock_synced = true;
    merge_pending_locked(today, !was_synced);
    if (dirty_mask) k_work_reschedule(&save_work, K_SECONDS(5));

    uint16_t valid_days[KBL_DAYS];
    uint16_t est_mask = 0;
    unsigned count = 0;
    for (unsigned i = 0; i < KBL_DAYS; i++) {
        uint16_t d = (uint16_t)(today - i);
        const struct kbl_day_bucket *b = &days[d % KBL_DAYS];
        if (b->day != d) continue;
        bool non_zero = false;
        for (unsigned k = 0; k < KBL_KEYS; k++) {
            if (b->count[k]) {
                non_zero = true;
                break;
            }
        }
        if (!non_zero) continue;
        valid_days[count++] = d;
        if (b->estimated) est_mask |= (uint16_t)(1u << i);
    }

    uint32_t sid = source_id();
    out[0] = 1u;
    sys_put_le16(index, out + 1);
    out[3] = 0u;
    sys_put_le32(sid, out + 4);

    if (index == 65535u) {
        sys_put_le16((uint16_t)count, out + 8);
        sys_put_le16((uint16_t)KBL_KEYS, out + 10);
        for (unsigned side = 0; side < 2u; side++) {
            uint8_t *blk = out + 12u + side * 12u;
            const struct kbl_power_track *p = &power[side];
            if (p->seen) {
                uint32_t elapsed = (now_ms - p->first_ms) / 1000u;
                uint8_t drop = p->start_level > p->level ? (uint8_t)(p->start_level - p->level) : 0;
                uint8_t chg = (side == 0 && zmk_usb_is_powered()) ? 2u : 0u;
                blk[0] = 1u | chg | 4u;
                blk[1] = p->level;
                blk[2] = drop;
                blk[3] = side == 0 ? (uint8_t)(est_mask & 0xFFu) : (uint8_t)((est_mask >> 8) & 0xFFu);
                sys_put_le32(now_ms / 1000u, blk + 4);
                sys_put_le32(elapsed, blk + 8);
            } else {
                blk[3] = side == 0 ? (uint8_t)(est_mask & 0xFFu) : (uint8_t)((est_mask >> 8) & 0xFFu);
            }
        }
        const char *rev = KB_LINK_FW_REV;
        size_t rlen = strlen(rev);
        if (rlen > 8u) rlen = 8u;
        memcpy(out + 36, rev, rlen);
        k_mutex_unlock(&usage_mutex);
        return KBL_STATS_HEADER_BYTES;
    }

    if (index >= count) {
        out[3] = 2u;
        k_mutex_unlock(&usage_mutex);
        return 12u;
    }

    uint16_t d = valid_days[index];
    const struct kbl_day_bucket *b = &days[d % KBL_DAYS];
    sys_put_le16(d, out + 8);
    sys_put_le16((uint16_t)KBL_KEYS, out + 10);
    for (unsigned k = 0; k < KBL_KEYS; k++) {
        sys_put_le32(b->count[k], out + 12u + k * 4u);
    }
    k_mutex_unlock(&usage_mutex);
    return KBL_STATS_ROW_BYTES;
}

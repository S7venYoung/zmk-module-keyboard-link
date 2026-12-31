/* SPDX-License-Identifier: MIT */
#include "kb_link_uuid.h"
struct kbl_view {
    bt_gatt_attr_func_t callback;
    void *data;
    uint16_t first;
    bool visible;
};
static uint8_t kbl_visit(const struct bt_gatt_attr *attr, uint16_t handle, void *data) {
    struct kbl_view *v = data;
    if (!bt_uuid_cmp(attr->uuid, BT_UUID_GATT_PRIMARY)) {
        const struct bt_uuid *svc = attr->user_data;
        v->visible = !bt_uuid_cmp(svc, BT_UUID_GAP) || !bt_uuid_cmp(svc, BT_UUID_GATT) ||
                     !bt_uuid_cmp(svc, BT_UUID_DECLARE_128(KB_LINK_UUID(0)));
    } else if (!bt_uuid_cmp(attr->uuid, BT_UUID_GATT_SECONDARY)) {
        v->visible = false;
    }
    if (handle >= v->first && v->visible) return v->callback(attr, handle, v->data);
    return BT_GATT_ITER_CONTINUE;
}
static void kbl_foreach(struct bt_conn *conn, uint16_t start, uint16_t end,
                        bt_gatt_attr_func_t cb, void *data) {
#if IS_ENABLED(CONFIG_ZMK_KB_LINK)
    if (conn->id == BT_ID_DEFAULT) {
        bt_gatt_foreach_attr(start, end, cb, data);
        return;
    }
    struct kbl_view v = {.callback = cb, .data = data, .first = start};
    bt_gatt_foreach_attr(1, end, kbl_visit, &v);
#else
    ARG_UNUSED(conn);
    bt_gatt_foreach_attr(start, end, cb, data);
#endif
}

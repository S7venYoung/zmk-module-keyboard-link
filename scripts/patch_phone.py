#!/usr/bin/env python3
"""Isolate the second LE identity (Keyboard Link) from HID profiles and split.

Safe to apply once per West workspace: all hooks are gated on
IS_ENABLED(CONFIG_ZMK_KB_LINK) so peripheral / non-link targets in the same
workspace build cleanly without reverting the patch.
"""
from pathlib import Path
import sys


def patch(app, zephyr):
    app = Path(app)
    host = Path(zephyr) / 'subsys/bluetooth/host'
    src_dir = Path(__file__).resolve().parents[1] / 'src'
    marker = host / 'kb_link_phone_filter.h'
    if marker.exists():
        print('Keyboard Link: workspace already patched, skipping')
        return

    changes = {}

    def edit(path, old, new, count=1):
        text = changes.get(path) or path.read_text()
        if text.count(old) != count:
            raise RuntimeError(
                f'{path}: expected {count} instances of {old!r}, found {text.count(old)}'
            )
        changes[path] = text.replace(old, new)

    edit(app / 'include/zmk/ble.h',
         'CONFIG_BT_MAX_PAIRED',
         '(CONFIG_BT_MAX_PAIRED - IS_ENABLED(CONFIG_ZMK_KB_LINK))', 2)

    ble = app / 'src/ble.c'
    edit(ble, 'if (info.role != BT_CONN_ROLE_PERIPHERAL) {',
         'if (info.id != BT_ID_DEFAULT || info.role != BT_CONN_ROLE_PERIPHERAL) {', 3)
    check = '    if (info.role == BT_CONN_ROLE_PERIPHERAL && !pairing_allowed_for_current_profile(conn)) {'
    edit(ble, check, '''    if (info.id != BT_ID_DEFAULT) {
#if IS_ENABLED(CONFIG_ZMK_KB_LINK)
        extern bool kb_link_phone_pairing(struct bt_conn *);
        return kb_link_phone_pairing(conn) ? BT_SECURITY_ERR_SUCCESS : BT_SECURITY_ERR_PAIR_NOT_ALLOWED;
#else
        return BT_SECURITY_ERR_PAIR_NOT_ALLOWED;
#endif
    }
''' + check)

    split = app / 'src/split/bluetooth/central.c'
    hook = 'static void split_central_disconnected(struct bt_conn *conn, uint8_t reason) {'
    edit(split, hook, hook + '''
    struct bt_conn_info kbl_info;
    if (bt_conn_get_info(conn, &kbl_info) || kbl_info.id != BT_ID_DEFAULT) return;''')

    att = host / 'att.c'
    edit(att, 'bt_gatt_foreach_attr(', 'kbl_foreach(chan->att->conn, ', 9)
    anchor = '/* Descriptor of application-specific authorization callbacks'
    edit(att, anchor, '#include "kb_link_phone_filter.h"\n\n' + anchor)
    changes[marker] = (src_dir / 'phone_filter.h').read_text()
    changes[host / 'kb_link_uuid.h'] = (src_dir / 'phone_uuid.h').read_text()

    gap = host / 'gatt.c'
    edit(gap, 'const char *name = bt_get_name();', '''#if IS_ENABLED(CONFIG_ZMK_KB_LINK)
\tconst char *name = conn && conn->id == 1 ? CONFIG_ZMK_KB_LINK_DEVICE_NAME : bt_get_name();
#else
\tconst char *name = bt_get_name();
#endif''')
    edit(gap, 'uint16_t appearance = sys_cpu_to_le16(bt_get_appearance());',
         'uint16_t appearance = sys_cpu_to_le16(IS_ENABLED(CONFIG_ZMK_KB_LINK) && conn && conn->id == 1 ? 0 : bt_get_appearance());')
    for opt, value in [('MIN_INT', 24), ('MAX_INT', 36), ('LATENCY', 0), ('TIMEOUT', 400)]:
        edit(gap, f'sys_cpu_to_le16(CONFIG_BT_PERIPHERAL_PREF_{opt});',
             f'sys_cpu_to_le16(IS_ENABLED(CONFIG_ZMK_KB_LINK) && conn && conn->id == 1 ? {value} : CONFIG_BT_PERIPHERAL_PREF_{opt});')

    edit(host / 'conn.c', '} else if (IS_ENABLED(CONFIG_BT_GAP_AUTO_UPDATE_CONN_PARAMS)) {',
         '} else if (conn->id == BT_ID_DEFAULT && IS_ENABLED(CONFIG_BT_GAP_AUTO_UPDATE_CONN_PARAMS)) {')

    for path, data in changes.items():
        path.write_text(data)
    print('Keyboard Link: companion identity isolated from HID profiles and split')


if __name__ == '__main__':
    patch(*sys.argv[1:])

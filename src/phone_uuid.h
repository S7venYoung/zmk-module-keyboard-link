/* SPDX-License-Identifier: MIT */
#pragma once
#define KB_LINK_ID 1
#ifdef CONFIG_ZMK_KB_LINK_DEVICE_NAME
#define KB_LINK_NAME CONFIG_ZMK_KB_LINK_DEVICE_NAME
#else
#define KB_LINK_NAME "Keyboard Link"
#endif
#define KB_LINK_UUID(n) BT_UUID_128_ENCODE(0xae760000 + (n), 0x6699, 0x4a8c, 0x857a, 0x8d186f950d64)

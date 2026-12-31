#!/usr/bin/env python3
"""Host-side unit tests for kb_link.h."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

TEST_C = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "kb_link.h"

int main(void) {
    /* 1. CRC32 check ("123456789" -> 0xCBF43926) */
    const uint8_t s[] = "123456789";
    assert(kbl_crc32(s, 9) == 0xCBF43926u);

    /* 2. Clock sanity */
    assert(kbl_clock_ok(20000, 0));
    assert(kbl_clock_ok(20000, 86399));
    assert(!kbl_clock_ok(18999, 10));
    assert(!kbl_clock_ok(20000, 86400));

    /* 3. VLINK chunk reassembly */
    struct kbl_vlink_rx rx = {0};
    uint8_t p1[12] = {0xC0, 'V', 'T', 1, KBL_VT_INFO, 0, 0, 0, 0, 0, 0, 0};
    int n = kbl_vlink_feed(&rx, p1, sizeof(p1));
    assert(n == 11);
    assert(rx.buf[3] == KBL_VT_INFO);

    uint8_t m1[11] = {0x80, 'V', 'T', 1, KBL_VT_DATA, 1, 2, 3, 4, 0, 0};
    uint8_t m2[6]  = {0x41, 0, 0xAA, 0xBB, 0xCC, 0xDD};
    assert(kbl_vlink_feed(&rx, m1, sizeof(m1)) == 0);
    n = kbl_vlink_feed(&rx, m2, sizeof(m2));
    assert(n == 15);
    assert(rx.buf[11] == 0xAA && rx.buf[14] == 0xDD);

    /* 4. Wire layout invariants */
    assert(KBL_STATS_ROW_BYTES == 12u + KBL_KEYS * 4u);
    assert(KBL_FRAME_BYTES == 816u);
    assert(sizeof(struct kbl_status_msg) == 20u);

    printf("kb_link host tests passed (KBL_KEYS=%u)\n", KBL_KEYS);
    return 0;
}
"""


def main() -> None:
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "test.c"
        exe = Path(td) / "test"
        src.write_text(TEST_C)
        for key_count in (42, 64, 85):
            subprocess.run(
                [
                    "cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    f"-DCONFIG_ZMK_KB_LINK_KEY_COUNT={key_count}",
                    f"-I{ROOT / 'include'}", str(src), "-o", str(exe),
                ],
                check=True,
            )
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    main()

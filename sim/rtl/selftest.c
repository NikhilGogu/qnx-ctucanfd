/*
 * Copyright 2026 Yashaswin Sharma Puranik
 * SPDX-License-Identifier: Apache-2.0
 *
 * Host selftest for bridge.c. It serves the bridge with the fake core of
 * tests/host, in the place of the VHDL test bench. It shows that the eight
 * scenarios run to the end, that the request protocol has no deadlock, and
 * that every check marked for the fake core agrees with it.
 *
 * It is not a test of the RTL. The fake core has no bus, so checks that need a
 * second node or the real state machine are not marked for it.
 *
 *   selftest          run scenarios 1 to 8
 *   selftest -p       print PREDICTIONS.md
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bridge.h"
#include "fake_core.h"

/* tests/host/fake_core.c is built with ctucan_rd and ctucan_wr renamed, because bridge.c owns those names. */
uint32_t fake_core_rd(const ctucan_hw_t *hw, uint32_t off);
void fake_core_wr(const ctucan_hw_t *hw, uint32_t off, uint32_t val);

/* The bit timing words of the CTU test bench (WORKLOG.md, Item 1): nominal brp 1 prop 1 ph1 3 ph2 3 sjw 3,
 * data brp 1 prop 0 ph1 2 ph2 2 sjw 2. */
#define TB_BTR      ((1u << 19) | (1u << 0) | (3u << 7) | (3u << 13) | (3u << 27))
#define TB_BTR_FD   ((1u << 19) | (0u << 0) | (2u << 7) | (2u << 13) | (2u << 27))

static ctucan_hw_t hw;

/* Puts a frame of the bridge's table into the fake RX FIFO, the way the core would. */
static void push_frame(int n, int count)
{
    uint32_t w[2 + 2 + 16];
    unsigned len = (unsigned)qnx_fr(n, FR_LEN), dlc = (unsigned)qnx_fr(n, FR_DLC);
    unsigned ext = (unsigned)qnx_fr(n, FR_EXT), rtr = (unsigned)qnx_fr(n, FR_RTR);
    unsigned fdf = (unsigned)qnx_fr(n, FR_FDF), brs = (unsigned)qnx_fr(n, FR_BRS);
    unsigned dwords = rtr ? 0 : (len + 3) / 4;
    uint32_t id = (uint32_t)qnx_fr(n, FR_ID);

    memset(w, 0, sizeof(w));
    w[1] = ext ? id : id << 18;
    for (unsigned i = 0; i < dwords; i++) {
        for (unsigned j = 0; j < 4 && 4 * i + j < len; j++) {
            w[4 + i] |= (uint32_t)qnx_fr(n, FR_DATA + (int)(4 * i + j)) << (8 * j);
        }
    }
    unsigned rwcnt = rtr ? 3 : 3 + dwords;
    w[0] = dlc | rtr << 5 | ext << 6 | fdf << 7 | brs << 9 | rwcnt << 11;
    for (int k = 0; k < count; k++) {
        fake_rx_push(w, 1 + rwcnt);
    }
}

static int run(int scen)
{
    int checks, diffs, fake_diffs, accesses;
    int nreq = 0;

    fake_init(&hw);
    if (qnx_begin(scen, (int32_t)TB_BTR, (int32_t)TB_BTR_FD) != 0) {
        printf("selftest: scenario %d did not start\n", scen);
        return 1;
    }
    for (;;) {
        int k = qnx_next(20);

        nreq++;
        if (k == QN_RD) {
            qnx_reply((int32_t)fake_core_rd(&hw, (uint32_t)qnx_arg(0)));
        } else if (k == QN_WR) {
            fake_core_wr(&hw, (uint32_t)qnx_arg(0), (uint32_t)qnx_arg(1));
            qnx_reply(0);
        } else if (k == QN_SYNC) {
            int code = qnx_arg(0), a = qnx_arg(1), b = qnx_arg(2);

            if (code == SY_SEND) {
                push_frame(a, b);
                qnx_reply(1);
            } else if (code == SY_RX_AT_TEST) {
                qnx_reply(0);       /* the fake core has no second node */
            } else {
                qnx_reply(1);
            }
        } else if (k == QN_DONE) {
            break;
        } else {
            printf("selftest: scenario %d timed out waiting for the worker\n", scen);
            return 1;
        }
    }
    qnx_stats(&checks, &diffs, &fake_diffs, &accesses);
    printf("selftest: scenario %d: %d requests, %d checks, %d differ, %d of those on the fake core list\n", scen,
           nreq, checks, diffs, fake_diffs);
    return fake_diffs != 0;
}

int main(int argc, char **argv)
{
    int bad = 0;

    if (argc > 1 && strcmp(argv[1], "-p") == 0) {
        qnx_print_predictions(stdout);
        return 0;
    }
    qnx_set_poll_limit(40);
    for (int s = 1; s <= 8; s++) {
        bad += run(s);
    }
    printf("selftest: %s\n", bad ? "FAIL" : "PASS");
    return bad != 0;
}

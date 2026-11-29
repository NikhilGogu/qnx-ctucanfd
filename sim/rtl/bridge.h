/*
 * Copyright 2026 Yashaswin Sharma Puranik
 * SPDX-License-Identifier: Apache-2.0
 *
 * Bridge between the frozen driver file src/ctucanfd_hw.c and a simulator.
 *
 * The driver runs in a worker thread. Each register access it makes
 * (ctucan_rd, ctucan_wr) becomes a request. The side that serves the registers
 * calls qnx_next() to take the request, does the access, and answers with
 * qnx_reply(). That side is the VHDL test bench (qnx_seq_ftest.vhd, through
 * NVC VHPIDIRECT) or, in selftest.c, the fake core of tests/host.
 *
 * Every function that VHDL calls takes and returns plain 32 bit integers.
 */
#ifndef QNX_SIM_BRIDGE_H
#define QNX_SIM_BRIDGE_H

#include <stdint.h>
#include <stdio.h>

/* What qnx_next() returns. */
enum { QN_RD = 1, QN_WR = 2, QN_SYNC = 3, QN_DONE = 4, QN_TIMEOUT = 5 };

/* Work for the bus side of the test bench, asked for by a scenario (QN_SYNC). */
enum {
    SY_RX_AT_TEST = 1,      /* a = frame number: TEST_NODE receives the next frame, reply 1 if bit exact;
                             * b = 0 or 1: the normal poll budget, b > 1: b times the budget (only the QNX_EXP_DRVBT build sends b > 1) */
    SY_SEND = 2,            /* a = frame number, b = count: TEST_NODE sends it b times, reply 1 if sent */
    SY_NOACK = 3,           /* a = 1: TEST_NODE stops acknowledging; a = 0: it acknowledges again */
    SY_SET_TEC = 4,         /* a = value: DUT in test mode gets TEC = a (REC = 0) */
    SY_RELEASE_TSTM = 5,    /* DUT leaves test mode */
    SY_WAIT_SP = 6,         /* a = n: wait for n sample points on the DUT */
    SY_SET_BT = 7           /* a = BTR word, b = BTR_FD word: TEST_NODE is disabled, gets both words, is enabled and
                             * waited for until error active; reply 1 if it read both words back. Only the
                             * QNX_EXP_DRVBT build sends it. */
};

/* Called by VHDL (VHPIDIRECT) and by selftest.c. */
int32_t qnx_begin(int32_t scenario, int32_t btr, int32_t btr_fd);
int32_t qnx_next(int32_t timeout_ticks);
int32_t qnx_arg(int32_t i);
int32_t qnx_reply(int32_t v);
int32_t qnx_fr(int32_t n, int32_t field);
int32_t qnx_failures(void);

/* For selftest.c only. */
void    qnx_set_poll_limit(int32_t n);
void    qnx_stats(int *checks, int *diffs, int *fake_diffs, int *accesses);
void    qnx_print_predictions(FILE *f);
int     qnx_frame_count(void);

/* Frame table fields for qnx_fr(). Data bytes are fields 16 + i. */
enum { FR_ID = 0, FR_DLC = 1, FR_EXT = 2, FR_RTR = 3, FR_FDF = 4, FR_BRS = 5, FR_LEN = 6, FR_DATA = 16 };

#endif

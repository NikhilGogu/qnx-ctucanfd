/*
 * Copyright 2026 Yashaswin Sharma Puranik
 * SPDX-License-Identifier: Apache-2.0
 *
 * Bridge between src/ctucanfd_hw.c (unchanged, built with -DCTUCAN_HW_EXTERN_IO)
 * and a simulator. See bridge.h for the protocol and checks.def for the checks.
 *
 * Eight scenario entry functions run the driver. They call the public ctucan_hw_*
 * functions. Where dev-can-ctucanfd.c makes a single register access that has no
 * ctucan_hw_* function (COMMAND.CDO, COMMAND.ERCRST, INT_STAT write one to clear),
 * the scenario makes the same access with the same constant and says so in a
 * comment ("replay of src/dev-can-ctucanfd.c:<line>"). Plain probe reads (RD) only
 * look at a register; they change nothing.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bridge.h"
#include "ctucanfd_hw.h"

#if defined(QNX_EXP_SSP) && defined(QNX_EXP_DRVBT)
#error "QNX_EXP_SSP and QNX_EXP_DRVBT are separate experiments: switch on one"
#endif

/* ---------- check table (checks.def) ---------- */

enum chk_id {
#define X(n, ...) n,
#include "checks.def"
#undef X
    CHK_COUNT
};

typedef struct {
    const char *name;
    int scen;
    const char *rows, *what, *ds, *ctu, *pred;
    uint32_t mask, e1, e2;
    const char *qemu;
    int fake;
    const char *flag;
} chk_t;

static const chk_t tbl[] = {
#define X(n, s, r, w, d, c, p, m, e1, e2, q, f, fl) { #n, s, r, w, d, c, p, m, e1, e2, q, f, fl },
#include "checks.def"
#undef X
};

static const char *const scen_name[] = {
    "", "identify and reset", "start with the test bench bit timing", "send", "four buffers at once",
    "receive", "overrun", "errors, bus-off, recovery", "stop"
};

/* The two bit timing checks expect the word the driver wrote, known only at run time. */
static bool dynamic(int id)
{
    return id == C2_BTR || id == C2_BTRFD;
}

/* ---------- state of one run ---------- */

static int n_checks, n_diffs, n_fake_diffs, n_info;
static int n_rd, n_wr, n_sync;
static int poll_limit = 200000;
static uint32_t tb_btr, tb_btr_fd;

static void say(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    fflush(stdout);
}

static void chkx(int id, uint32_t v, uint32_t e1, uint32_t e2)
{
    const chk_t *c = &tbl[id];
    bool ok = c->mask == 0 || (v & c->mask) == (e1 & c->mask) || (v & c->mask) == (e2 & c->mask);

    n_checks++;
    if (c->mask == 0) {
        n_info++;
    } else if (!ok) {
        n_diffs++;
        if (c->fake) {
            n_fake_diffs++;
        }
    }
    say("QNXSIM CHECK %-15s s%d rows %-14s | RTL 0x%08x | driver 0x%08x", c->name, c->scen, c->rows, v & c->mask, e1 & c->mask);
    if (e2 != e1) {
        say(" or 0x%08x", e2 & c->mask);
    }
    say(" (mask 0x%x) | QEMU 6.2: %s | %s | %s\n", c->mask, c->qemu, c->what,
        c->mask == 0 ? "INFO" : ok ? "OK" : "DIFF");
}

static void chk(int id, uint32_t v)
{
    chkx(id, v, tbl[id].e1, tbl[id].e2);
}

static void note(const char *fmt, ...)
{
    va_list ap;
    char buf[200];

    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    say("QNXSIM NOTE %s\n", buf);
}

/* TX_COMMAND takes effect two clock edges after the write: the command bit is a one shot of the
 * register map, the TXT buffer registers it once more, and its state machine changes state on the
 * next edge (txt_buffer_even.vhd:291-302, txt_buffer_fsm.vhd:210-214 and 374-383 of CTU v2.7).
 * CTU's own tests wait for it (tx_cmd_set_ready_ftest.vhd:141-143). A read 20 ns after the write
 * can still see the old state. Two discarded reads of TX_STATUS let the command settle; they are
 * outside the driver and do not change any expected value. */
#define TX_SETTLE() do { (void)RD(CTUCAN_TX_STATUS); (void)RD(CTUCAN_TX_STATUS); } while (0)

#if defined(QNX_EXP_SSP) || defined(QNX_EXP_DRVBT)
/* Log only line of an experiment (SSP, DRVBT). It is not one of the checks and is not counted as one. */
static void exp_info(const char *what, uint32_t v)
{
    say("QNXSIM EXP INFO %-22s | 0x%08x\n", what, v);
}
#endif

#ifdef QNX_EXP_DRVBT
/* Same, for a yes or no answer. */
static void exp_text(const char *what, const char *v)
{
    say("QNXSIM EXP INFO %-22s | %s\n", what, v);
}
#endif

/* A driver call that must succeed for the scenario to mean anything. */
static void must(int rc, const char *what)
{
    if (rc != 0) {
        n_diffs++;
        n_fake_diffs++;
        say("QNXSIM FAIL %s returned %d\n", what, rc);
    }
}

/* ---------- the mailbox between the worker thread and the simulator ---------- */

enum { MB_IDLE, MB_REQ, MB_TAKEN, MB_REPLY };

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv_req = PTHREAD_COND_INITIALIZER;
static pthread_cond_t cv_rep = PTHREAD_COND_INITIALIZER;
static struct {
    int state, kind;
    uint32_t a, b, c, reply;
} mb;
static bool worker_live, worker_done;
static pthread_t worker;
static int scenario_no;

static uint32_t post(int kind, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t r;

    pthread_mutex_lock(&mu);
    mb.kind = kind;
    mb.a = a;
    mb.b = b;
    mb.c = c;
    mb.state = MB_REQ;
    pthread_cond_signal(&cv_req);
    while (mb.state != MB_REPLY) {
        pthread_cond_wait(&cv_rep, &mu);
    }
    r = mb.reply;
    mb.state = MB_IDLE;
    pthread_mutex_unlock(&mu);
    return r;
}

/* The two functions the unchanged driver file calls. The hw argument is not needed here. */
uint32_t ctucan_rd(const ctucan_hw_t *hw, uint32_t off)
{
    (void)hw;
    n_rd++;
    return post(QN_RD, off, 0, 0);
}

void ctucan_wr(const ctucan_hw_t *hw, uint32_t off, uint32_t val)
{
    (void)hw;
    n_wr++;
    (void)post(QN_WR, off, val, 0);
#ifdef QNX_EXP_MODEWAIT
    /* EXPERIMENT (off by default, -DQNX_EXP_MODEWAIT): two discarded reads of MODE after every write to
     * MODE, so that the next write reaches the core later than one clock. Tests whether the
     * INT_STAT difference of scenario 8 is a bus spacing effect of the harness. Nothing in src/ changes. */
    if (off == CTUCAN_MODE) {
        (void)ctucan_rd(hw, CTUCAN_MODE);
        (void)ctucan_rd(hw, CTUCAN_MODE);
    }
#endif
}

static ctucan_hw_t hw;      /* base and fi are not used: every access goes through the two functions above */

#define RD(off)     ctucan_rd(&hw, (off))
#define WR(off, v)  ctucan_wr(&hw, (off), (v))

static uint32_t sync_req(int code, uint32_t a, uint32_t b)
{
    n_sync++;
    return post(QN_SYNC, (uint32_t)code, a, b);
}

/* ---------- frames ---------- */

#ifdef QNX_EXP_DRVBT
#define NFRM 12                 /* frame 11 is the extra frame of the drvbt experiment */
#else
#define NFRM 11
#endif

typedef struct {
    uint32_t id;                /* 11 bit for standard, 29 bit for extended */
    unsigned ext, rtr, fdf, brs, dlc, len;
    uint8_t dat[64];
} frm_t;

static frm_t frm[NFRM];

static void frm_init(void)
{
    static const uint32_t small_id[4] = { 0x7f0, 0x0a1, 0x5c2, 0x133 };

    memset(frm, 0, sizeof(frm));
    /* 0: classic, standard id, 8 bytes */
    frm[0] = (frm_t){ .id = 0x123, .dlc = 8, .len = 8 };
    /* 1: classic, extended id, 5 bytes */
    frm[1] = (frm_t){ .id = 0x15a5a5a5, .ext = 1, .dlc = 5, .len = 5 };
    /* 2: remote frame, standard id, DLC 4 */
    frm[2] = (frm_t){ .id = 0x2c4, .rtr = 1, .dlc = 4, .len = 4 };
    /* 3: CAN FD, extended id, 64 bytes, bit rate switch */
    frm[3] = (frm_t){ .id = 0x0ace1234, .ext = 1, .fdf = 1, .brs = 1, .dlc = 15, .len = 64 };
    for (unsigned i = 0; i < 8; i++) {
        frm[0].dat[i] = (uint8_t)(0xa0 + i);
    }
    for (unsigned i = 0; i < 5; i++) {
        frm[1].dat[i] = (uint8_t)(0x10 + 3 * i);
    }
    for (unsigned i = 0; i < 64; i++) {
        frm[3].dat[i] = (uint8_t)(7 * i + 3);
    }
    /* 4 to 7: four buffers at once, ids not in FIFO order */
    for (unsigned k = 0; k < 4; k++) {
        frm[4 + k] = (frm_t){ .id = small_id[k], .dlc = 2, .len = 2 };
        frm[4 + k].dat[0] = (uint8_t)k;
        frm[4 + k].dat[1] = (uint8_t)(0xf0 + k);
    }
    /* 8 to 10: frames that nobody acknowledges */
    for (unsigned k = 0; k < 3; k++) {
        frm[8 + k] = (frm_t){ .id = 0x111u * (k + 1), .dlc = 1, .len = 1 };
        frm[8 + k].dat[0] = (uint8_t)(0x5a + k);
    }
#ifdef QNX_EXP_DRVBT
    /* 11: CAN FD, extended id, 64 bytes, NO bit rate switch (extra frame of the drvbt experiment) */
    frm[11] = (frm_t){ .id = 0x0ace1234, .ext = 1, .fdf = 1, .brs = 0, .dlc = 15, .len = 64 };
    for (unsigned i = 0; i < 64; i++) {
        frm[11].dat[i] = (uint8_t)(11 * i + 5);
    }
#endif
}

int qnx_frame_count(void)
{
    return NFRM;
}

int32_t qnx_fr(int32_t n, int32_t f)
{
    if (n < 0 || n >= NFRM) {
        return -1;
    }
    const frm_t *p = &frm[n];

    switch (f) {
    case FR_ID:  return (int32_t)p->id;
    case FR_DLC: return (int32_t)p->dlc;
    case FR_EXT: return (int32_t)p->ext;
    case FR_RTR: return (int32_t)p->rtr;
    case FR_FDF: return (int32_t)p->fdf;
    case FR_BRS: return (int32_t)p->brs;
    case FR_LEN: return (int32_t)p->len;
    default:
        if (f >= FR_DATA && f < FR_DATA + 64) {
            return p->dat[f - FR_DATA];
        }
        return -1;
    }
}

static void mk_msg(int n, CAN_MSG *m)
{
    const frm_t *p = &frm[n];

    memset(m, 0, sizeof(*m));
    m->len = (uint8_t)p->len;
    m->mid = p->ext ? p->id : p->id << 18;          /* the driver keeps a standard id in bits 28 to 18 */
    m->ext.is_extended_mid = p->ext;
    m->ext.is_remote_frame = p->rtr;
    memcpy(m->dat, p->dat, p->len);
}

static bool same_frame(int n, const CAN_MSG *m, const ctucan_flags_t *fl)
{
    const frm_t *p = &frm[n];

    if (m->mid != (p->ext ? p->id : p->id << 18) || m->len != p->len || m->ext.is_extended_mid != p->ext ||
        m->ext.is_remote_frame != p->rtr || fl->fdf != (p->fdf != 0) || fl->brs != (p->brs != 0)) {
        return false;
    }
    return p->rtr || memcmp(m->dat, p->dat, p->len) == 0;
}

/* ---------- helpers for the scenarios ---------- */

#define INT_ENA_USED 0xc5cu     /* RBNEI | DOI | TXBHCI | EWLI | FCSI | BEI, as the driver starts with */

static ctucan_bt_t bt_decode(uint32_t w, bool data)
{
    ctucan_bt_t bt;

    bt.prop = (uint8_t)((w >> BTR_PROP_SHIFT) & (data ? 0x3fu : 0x7fu));
    bt.ph1 = (uint8_t)((w >> BTR_PH1_SHIFT) & (data ? 0x1fu : 0x3fu));
    bt.ph2 = (uint8_t)((w >> BTR_PH2_SHIFT) & (data ? 0x1fu : 0x3fu));
    bt.brp = (uint16_t)((w >> BTR_BRP_SHIFT) & 0xffu);
    bt.sjw = (uint8_t)((w >> BTR_SJW_SHIFT) & 0x1fu);
    return bt;
}

/* The bit timing is the one the test bench set up. Its data phase is 5 time quanta, below
 * what ctucan_bt_check() accepts, so ctucan_bt_calc() is not used. */
static ctucan_hw_cfg_t cfg_tb(bool retr, unsigned retr_max)
{
    ctucan_hw_cfg_t c;

    memset(&c, 0, sizeof(c));
    c.fd = true;
    c.retr_limit = retr;
    c.retr_max = (uint8_t)retr_max;
    c.nominal = bt_decode(tb_btr, false);
    c.data = bt_decode(tb_btr_fd, true);
    return c;
}

#ifdef QNX_EXP_DRVBT
/* EXPERIMENT (off by default, -DQNX_EXP_DRVBT): the bit timing that the driver's own defaults give.
 * Values of src/dev-can-ctucanfd.c:1371-1375 (clk_hz 100000000, bitrate 500000, dbitrate 2000000,
 * sp 875, dsp 750); the driver calls ctucan_bt_calc with them at lines 1394-1395. The clock of the
 * bench target is 100 MHz as well (sim/ts_sim_config.yml:210 of the CTU clone), so the register words
 * are the same in the bench. */
#define DRVBT_CLK_HZ    100000000u
#define DRVBT_BITRATE   500000u
#define DRVBT_DBITRATE  2000000u
#define DRVBT_SP        875u
#define DRVBT_DSP       750u
/* Poll budget factor for SY_RX_AT_TEST: a frame at this timing lasts several times longer than at
 * the bench timing (see WORKLOG.md, experiment drvbt, item 1). */
#define DRVBT_RX_MULT   10u

static int drvbt_bt(ctucan_bt_t *nom, ctucan_bt_t *dat)
{
    int a = ctucan_bt_calc(DRVBT_CLK_HZ, DRVBT_BITRATE, DRVBT_SP, false, nom);
    int b = ctucan_bt_calc(DRVBT_CLK_HZ, DRVBT_DBITRATE, DRVBT_DSP, true, dat);

    return a != 0 ? a : b;
}

static ctucan_hw_cfg_t cfg_drvbt(bool retr, unsigned retr_max)
{
    ctucan_hw_cfg_t c = cfg_tb(retr, retr_max);     /* fd and retransmit limit as in the plain run */

    must(drvbt_bt(&c.nominal, &c.data), "ctucan_bt_calc (driver default timing)");
    return c;
}
#endif

static uint32_t poll_until(uint32_t off, uint32_t mask, uint32_t want)
{
    uint32_t v = 0;

    for (int i = 0; i < poll_limit; i++) {
        v = RD(off);
        if ((v & mask) == want) {
            break;
        }
    }
    return v;
}

static void bring_up(const ctucan_hw_cfg_t *cfg)
{
    must(ctucan_hw_reset(&hw), "ctucan_hw_reset");
    ctucan_hw_start(&hw, cfg, INT_ENA_USED);
}

/* The driver holds TX until error active (src/dev-can-ctucanfd.c:227). */
static uint32_t wait_era(void)
{
    return poll_until(CTUCAN_EWL_ERP_FAULT, FS_ERA, FS_ERA);
}

static void put(unsigned buf, int n)
{
    CAN_MSG m;

    mk_msg(n, &m);
    must(ctucan_hw_txt_write(&hw, buf, &m, frm[n].fdf != 0, frm[n].brs != 0), "ctucan_hw_txt_write");
}

static unsigned count_state(uint32_t txs, unsigned nbuf, unsigned st)
{
    unsigned n = 0;

    for (unsigned b = 0; b < nbuf; b++) {
        n += TXT_STATE(txs, b) == st;
    }
    return n;
}

/* ---------- scenario 1: identify and reset ---------- */

static void scn1(void)
{
    unsigned major = 0, minor = 0;
    int rc = ctucan_hw_identify(&hw, &major, &minor);

    chk(C1_IDENT, (uint32_t)rc);
    chk(C1_VERSION, major << 8 | minor);
    chk(C1_RESET_RC, (uint32_t)ctucan_hw_reset(&hw));
    chk(C1_YOLO, RD(CTUCAN_YOLO));
    uint32_t m = RD(CTUCAN_MODE);
    chk(C1_MODE_CLR, m);
    chk(C1_MODE_BUILD, m);
}

/* ---------- scenario 2: start ---------- */

static void scn2(void)
{
    ctucan_hw_cfg_t cfg = cfg_tb(false, 0);

    must(ctucan_hw_reset(&hw), "ctucan_hw_reset");
    ctucan_hw_start(&hw, &cfg, INT_ENA_USED);
    /* first read after ENA: the core is still integrating (11 recessive bits) */
    chk(C2_FS_INTEG, RD(CTUCAN_EWL_ERP_FAULT));
    chk(C2_INT_MASK, RD(CTUCAN_INT_MASK_SET));
    chkx(C2_BTR, RD(CTUCAN_BTR), tb_btr, tb_btr);
    chkx(C2_BTRFD, RD(CTUCAN_BTR_FD), tb_btr_fd, tb_btr_fd);
    ctucan_bt_t n = bt_decode(tb_btr, false), d = bt_decode(tb_btr_fd, true);
    chk(C2_BT_ROUND, ctucan_bt_reg(&n) == tb_btr && ctucan_bt_reg(&d) == tb_btr_fd);
    chk(C2_RX_EMPTY, RD(CTUCAN_RX_STATUS));
    chk(C2_MODE, RD(CTUCAN_MODE));
    ctucan_hw_tx_prio(&hw, CTUCAN_TXT_BUFFERS, 0);
    chk(C2_PRIO, RD(CTUCAN_TX_PRIORITY));
    chk(C2_FS_ERA, wait_era());
    chk(C2_FCSI, RD(CTUCAN_INT_STAT));
    chk(C2_EWL, RD(CTUCAN_STATUS));
    /* the interrupt thread masks and unmasks the sources like this (src/dev-can-ctucanfd.c:735 to 746) */
    WR(CTUCAN_INT_ENA_CLR, INT_ENA_USED);
    chk(C2_INT_ENA_CLR, RD(CTUCAN_INT_ENA_SET));
    WR(CTUCAN_INT_ENA_SET, INT_ENA_USED);
    chk(C2_INT_ENA_SET, RD(CTUCAN_INT_ENA_SET));
    ctucan_hw_stop(&hw);
}

/* ---------- scenario 3: send ---------- */

#ifdef QNX_EXP_DRVBT
/* TEST_NODE gets the same two BTR words as the DUT (see qnx_seq_ftest.vhd, SY_SET_BT). */
static void drvbt_set_test_node(const ctucan_hw_cfg_t *cfg)
{
    uint32_t n = ctucan_bt_reg(&cfg->nominal), d = ctucan_bt_reg(&cfg->data);

    exp_info("BTR of TEST_NODE", n);
    exp_info("BTR_FD of TEST_NODE", d);
    must(sync_req(SY_SET_BT, n, d) == 1 ? 0 : 1, "SY_SET_BT (bit timing of TEST_NODE)");
}

/* One more frame after the four: CAN FD, 64 bytes, no bit rate switch, sent the way the others are.
 * Its outcome is printed as EXP INFO lines and is not one of the checks. If frame 3 left the DUT
 * with a busy buffer or not error active (a failed frame is retried without limit), the driver
 * would restart the core; the experiment does the same, with the same driver calls, so that the extra
 * frame does not depend on how frame 3 ended. */
static void drvbt_extra_frame(const ctucan_hw_cfg_t *cfg)
{
    uint32_t txs = RD(CTUCAN_TX_STATUS), fs = RD(CTUCAN_EWL_ERP_FAULT) & FS_MASK;
    bool restart = TXT_STATE(txs, 0) != TXT_ETY || fs != FS_ERA;

    exp_info("TX_STATUS before extra", txs);
    exp_info("FAULT_STATE before extra", fs);
    exp_text("restart before extra", restart ? "yes" : "no");
    if (restart) {
        ctucan_hw_stop(&hw);
        drvbt_set_test_node(cfg);
        bring_up(cfg);
        (void)wait_era();
        ctucan_hw_tx_prio(&hw, CTUCAN_TXT_BUFFERS, 0);
    }
    put(0, 11);
    ctucan_hw_txt_cmd(&hw, TXC_TXCR, 1u);
    TX_SETTLE();
    uint32_t seen = sync_req(SY_RX_AT_TEST, 11, DRVBT_RX_MULT);
    uint32_t st = poll_until(CTUCAN_TX_STATUS, 0xf, TXT_TOK);

    exp_text("extra frame bit exact", seen == 1 ? "yes" : "no");
    exp_info("extra buffer 0 state", TXT_STATE(st, 0));      /* 4 TX OK, 1 Ready, 2 TX in progress, 6 Failed */
    exp_info("ERR_CAPT after extra", RD(CTUCAN_ERR_CAPT));
    exp_info("REC_TEC after extra", RD(CTUCAN_REC_TEC));
    exp_info("word 0x80 after extra", RD(0x80u));
    ctucan_hw_txt_cmd(&hw, TXC_TXCE, 1u);
}
#endif

static void scn3(void)
{
#ifdef QNX_EXP_DRVBT
    ctucan_hw_cfg_t cfg = cfg_drvbt(false, 0);
    const uint32_t rx_mult = DRVBT_RX_MULT;
#else
    ctucan_hw_cfg_t cfg = cfg_tb(false, 0);
    const uint32_t rx_mult = 0;
#endif
    unsigned tok = 0, ety = 0;

    must(ctucan_hw_reset(&hw), "ctucan_hw_reset");
#ifdef QNX_EXP_DRVBT
    exp_info("word 0x80 after reset", RD(0x80u));
#endif
    chk(C3_TXST0, RD(CTUCAN_TX_STATUS));
#ifdef QNX_EXP_DRVBT
    /* The DUT is reset and off the bus. TEST_NODE gets the driver's timing before the DUT starts. */
    drvbt_set_test_node(&cfg);
#endif
#ifdef QNX_EXP_SSP
    /* EXPERIMENT (off by default, -DQNX_EXP_SSP): the test bench value of SSP_CFG, not done by the driver.
     * SSP_CFG is the upper half of word 0x80 (can_fd_register_map.vhd:130-131); source 0, offset 3 as in
     * sim/ts_sim_config.yml:206-207. Soft reset has cleared it and the driver never writes it. */
    WR(0x80u, 0x00030000u);
    exp_info("word 0x80 after write", RD(0x80u));
#endif
    ctucan_hw_start(&hw, &cfg, INT_ENA_USED);
    (void)wait_era();
    chk(C3_BOF, RD(CTUCAN_EWL_ERP_FAULT));
    ctucan_hw_tx_prio(&hw, CTUCAN_TXT_BUFFERS, 0);
    for (int i = 0; i < 4; i++) {
        put(0, i);
        ctucan_hw_txt_cmd(&hw, TXC_TXCR, 1u);
        if (i == 0) {
            TX_SETTLE();        /* the command takes two clock edges, see TX_SETTLE */
            chk(C3_RDY, ctucan_hw_txt_state(&hw, 0));
        }
        chk(C3_F0 + i, sync_req(SY_RX_AT_TEST, (uint32_t)i, rx_mult));
        tok += TXT_STATE(poll_until(CTUCAN_TX_STATUS, 0xf, TXT_TOK), 0) == TXT_TOK;
#if defined(QNX_EXP_SSP) || defined(QNX_EXP_DRVBT)
        if (i == 3) {
            exp_info("ERR_CAPT after frame 3", RD(CTUCAN_ERR_CAPT));
            exp_info("REC_TEC after frame 3", RD(CTUCAN_REC_TEC));
            exp_info("word 0x80 after frame 3", RD(0x80u));
        }
#endif
        if (i == 0) {
            chk(C3_TXBHCI, RD(CTUCAN_INT_STAT));
            WR(CTUCAN_INT_STAT, INT_TXBHCI);        /* replay of src/dev-can-ctucanfd.c:781 */
            chk(C3_TXBHCI_CLR, RD(CTUCAN_INT_STAT));
        }
        ctucan_hw_txt_cmd(&hw, TXC_TXCE, 1u);       /* replay of the retire step, src/dev-can-ctucanfd.c:447 */
        TX_SETTLE();            /* TXCE takes two clock edges as well: txt_buffer_fsm.vhd:308-316 */
        ety += ctucan_hw_txt_state(&hw, 0) == TXT_ETY;
    }
    chk(C3_TOK, tok);
    chk(C3_TXCE, ety);
#ifdef QNX_EXP_DRVBT
    drvbt_extra_frame(&cfg);
#endif
    ctucan_hw_stop(&hw);
}

/* ---------- scenario 4: four buffers ---------- */

static void scn4(void)
{
    ctucan_hw_cfg_t cfg = cfg_tb(false, 0);
    unsigned tok = 0;

    bring_up(&cfg);
    (void)wait_era();
    chk(C4_TXTCNT, RD(CTUCAN_TX_COMMAND));
    for (unsigned oldest = 0; oldest <= 2; oldest += 2) {
        for (unsigned b = 0; b < 4; b++) {
            put(b, 4 + (int)b);
        }
        ctucan_hw_tx_prio(&hw, CTUCAN_TXT_BUFFERS, oldest);
        ctucan_hw_txt_cmd(&hw, TXC_TXCR, 0xfu);
        if (oldest == 0) {
            TX_SETTLE();        /* the command takes two clock edges, see TX_SETTLE */
            uint32_t v = RD(CTUCAN_TX_STATUS);
            chk(C4_ALLRDY, 4u - count_state(v, 4, TXT_ETY));
        }
        unsigned in_order = 0;
        for (unsigned k = 0; k < 4; k++) {
            in_order += sync_req(SY_RX_AT_TEST, 4 + (oldest + k) % 4, 0) == 1;
        }
        chk(oldest == 0 ? C4_ORDER0 : C4_ORDER2, in_order);
        tok += count_state(poll_until(CTUCAN_TX_STATUS, 0xffff, 0x4444), 4, TXT_TOK);
        ctucan_hw_txt_cmd(&hw, TXC_TXCE, 0xfu);
    }
    chk(C4_ALLTOK, tok);
    ctucan_hw_stop(&hw);
}

/* ---------- scenario 5: receive ---------- */

static uint32_t wait_rx(unsigned n)
{
    uint32_t v = poll_until(CTUCAN_RX_STATUS, 0x7ff0u, n << 4);

    return RXST_RXFRC(v);
}

static void scn5(void)
{
    ctucan_hw_cfg_t cfg = cfg_tb(false, 0);
    unsigned count_ok = 0;
    CAN_MSG m;
    ctucan_flags_t fl;

    bring_up(&cfg);
    (void)wait_era();
    chk(C5_ERFM, RD(CTUCAN_MODE));
    chk(C5_SIZE, RD(CTUCAN_RX_MEM_INFO));

    /* probe: first word of a classic frame, then of a remote frame; each is flushed afterwards */
    (void)sync_req(SY_SEND, 0, 1);
    (void)wait_rx(1);
    chk(C5_FFW_BITS, RD(CTUCAN_RX_DATA));
    ctucan_hw_rx_flush(&hw);
    (void)sync_req(SY_SEND, 2, 1);
    (void)wait_rx(1);
    chk(C5_RTR_RWCNT, RD(CTUCAN_RX_DATA));
    ctucan_hw_rx_flush(&hw);
    chk(C5_FLUSH, RD(CTUCAN_RX_STATUS));

    for (int i = 0; i < 4; i++) {
        (void)sync_req(SY_SEND, (uint32_t)i, 1);
        count_ok += wait_rx(1) == 1 && ctucan_hw_rx_frames(&hw) == 1;
        int rc = ctucan_hw_rx(&hw, &m, &fl);
        chk(C5_RX0 + i, rc == 0 && same_frame(i, &m, &fl));
        if (rc != 0) {
            ctucan_hw_rx_flush(&hw);
        }
    }
    chk(C5_COUNT, count_ok);

    (void)sync_req(SY_SEND, 0, 2);
    (void)wait_rx(2);
    chk(C5_RBNEI, RD(CTUCAN_INT_STAT));
    (void)ctucan_hw_rx(&hw, &m, &fl);
    WR(CTUCAN_INT_STAT, INT_RBNEI);                 /* replay of src/dev-can-ctucanfd.c:874 */
    chk(C5_RBNEI_AGAIN, RD(CTUCAN_INT_STAT));
    ctucan_hw_rx_flush(&hw);
    ctucan_hw_stop(&hw);
}

/* ---------- scenario 6: overrun ---------- */

static void scn6(void)
{
    ctucan_hw_cfg_t cfg = cfg_tb(false, 0);

    bring_up(&cfg);
    (void)wait_era();
    (void)sync_req(SY_SEND, 0, 30);         /* more frames than the RX FIFO holds */
    chk(C6_DOI, RD(CTUCAN_INT_STAT));
    chk(C6_DOR, RD(CTUCAN_STATUS));
    note("frames left in the FIFO after the overrun: %u", ctucan_hw_rx_frames(&hw));
    WR(CTUCAN_COMMAND, CMD_CDO);            /* replay of src/dev-can-ctucanfd.c:771 */
    chk(C6_CDO, RD(CTUCAN_STATUS));
    WR(CTUCAN_INT_STAT, INT_DOI);           /* replay of src/dev-can-ctucanfd.c:772 */
    chk(C6_DOI_CLR, RD(CTUCAN_INT_STAT));
    ctucan_hw_rx_flush(&hw);
    ctucan_hw_stop(&hw);
}

/* ---------- scenario 7: errors, bus-off, recovery ---------- */

static void scn7(void)
{
    ctucan_hw_cfg_t cfg = cfg_tb(true, 2);

    /* A: nobody acknowledges; the retransmission limit of 2 ends the frame after three tries */
    bring_up(&cfg);
    (void)wait_era();
    (void)sync_req(SY_NOACK, 1, 0);
    put(0, 8);
    ctucan_hw_txt_cmd(&hw, TXC_TXCR, 1u);
    chk(C7_RETR, poll_until(CTUCAN_TX_STATUS, 0xf, TXT_ERR));
    chk(C7_ERR_TYPE, RD(CTUCAN_ERR_CAPT));
    chk(C7_BEI, RD(CTUCAN_INT_STAT));
    chk(C7_TEC, RD(CTUCAN_REC_TEC));
    ctucan_hw_txt_cmd(&hw, TXC_TXCE, 1u);
    ctucan_hw_stop(&hw);

    /* B: no retransmission limit; three buffers Ready, one aborted, then bus-off forced */
    cfg = cfg_tb(false, 0);
    bring_up(&cfg);
    (void)wait_era();
    ctucan_hw_tx_prio(&hw, CTUCAN_TXT_BUFFERS, 0);
    for (unsigned b = 0; b < 3; b++) {
        put(b, 8 + (int)b);
    }
    ctucan_hw_txt_cmd(&hw, TXC_TXCR, 0x7u);
    ctucan_hw_txt_cmd(&hw, TXC_TXCA, 0x4u);
    chk(C7_ABORT, TXT_STATE(poll_until(CTUCAN_TX_STATUS, 0xf00, TXT_ABT << 8), 2));
    /* Both TEC presets must happen with no frame in flight. A preset to 300 while buffer 0 was locked
     * gave bus off with no error frame: go_to_failed made the buffer Failed (txt_buffer_fsm.vhd:181-184,
     * 220-224) but the arbitrator stays locked, because only an error frame unlocks it
     * (tx_arbitrator_fsm.vhd:308-311, protocol_control_fsm.vhd:1515-1541). After the recovery the
     * protocol FSM issued a lock (protocol_control_fsm.vhd:2429-2433, 2460-2462) and both PSL
     * assertions fired (tx_arbitrator_fsm.vhd:545-546, txt_buffer_fsm.vhd:445-446). So: let the test
     * node acknowledge, wait until buffers 0 and 1 are TX OK, and preset only then. */
    (void)sync_req(SY_NOACK, 0, 0);
    (void)poll_until(CTUCAN_TX_STATUS, 0xff, 0x44);
    (void)sync_req(SY_SET_TEC, 150, 0);
    chk(C7_ERP, RD(CTUCAN_EWL_ERP_FAULT));
    (void)sync_req(SY_SET_TEC, 300, 0);
    chk(C7_BOF, poll_until(CTUCAN_EWL_ERP_FAULT, FS_BOF, FS_BOF));
    chk(C7_FCSI, RD(CTUCAN_INT_STAT));
    chk(C7_EWL, RD(CTUCAN_STATUS));
    /* In bus off with TBFBO a TX OK buffer set Ready goes to Ready and then to Failed
     * (txt_buffer_fsm.vhd:336-340, 220-224); no lock is possible in bus off. */
    ctucan_hw_txt_cmd(&hw, TXC_TXCR, 0x3u);
    chk(C7_TBFBO, count_state(poll_until(CTUCAN_TX_STATUS, 0xff, 0x66), 2, TXT_ERR));

    /* C: leave test mode (the test node acknowledges since part B), ask for recovery, wait for 128 x 11 recessive bits */
    (void)sync_req(SY_RELEASE_TSTM, 0, 0);
    WR(CTUCAN_COMMAND, CMD_ERCRST);         /* replay of src/dev-can-ctucanfd.c:524 */
    (void)sync_req(SY_WAIT_SP, 1500, 0);
    chk(C7_ERCRST, wait_era());
    chk(C7_BOF_GONE, RD(CTUCAN_EWL_ERP_FAULT));
    chk(C7_ERRNORM, RD(CTUCAN_ERR_NORM_FD));
    ctucan_hw_stop(&hw);
}

/* ---------- scenario 8: stop ---------- */

static void scn8(void)
{
    ctucan_hw_cfg_t cfg = cfg_tb(false, 0);

    bring_up(&cfg);
    (void)wait_era();
    ctucan_hw_tx_prio(&hw, CTUCAN_TXT_BUFFERS, 0);
    put(0, 0);
    ctucan_hw_txt_cmd(&hw, TXC_TXCR, 1u);
    chk(C8_PRE_TOK, poll_until(CTUCAN_TX_STATUS, 0xf, TXT_TOK));
    (void)sync_req(SY_SEND, 0, 1);
    (void)wait_rx(1);
    chk(C8_PRE_RX, RD(CTUCAN_RX_STATUS));
    ctucan_hw_stop(&hw);
    chk(C8_ENA_CLR, RD(CTUCAN_INT_ENA_SET));
    chk(C8_ENA, RD(CTUCAN_MODE));
    chk(C8_TXT_ETY, RD(CTUCAN_TX_STATUS));
    chk(C8_INTSTAT, RD(CTUCAN_INT_STAT));
    chk(C8_RX_FLUSH, RD(CTUCAN_RX_STATUS));
    chk(C8_RECTEC, RD(CTUCAN_REC_TEC));
}

static void (*const scenarios[])(void) = { NULL, scn1, scn2, scn3, scn4, scn5, scn6, scn7, scn8 };

/* ---------- worker thread and the calls from the simulator ---------- */

static void *worker_main(void *arg)
{
    (void)arg;
    scenarios[scenario_no]();
    pthread_mutex_lock(&mu);
    worker_done = true;
    pthread_cond_signal(&cv_req);
    pthread_mutex_unlock(&mu);
    return NULL;
}

int32_t qnx_begin(int32_t scenario, int32_t btr, int32_t btr_fd)
{
    if (scenario < 1 || scenario > 8 || worker_live) {
        return -1;
    }
    frm_init();
    n_checks = n_diffs = n_fake_diffs = n_info = n_rd = n_wr = n_sync = 0;
    tb_btr = (uint32_t)btr;
    tb_btr_fd = (uint32_t)btr_fd;
    scenario_no = scenario;
    mb.state = MB_IDLE;
    worker_done = false;
    say("QNXSIM BEGIN scenario %d (%s). BTR 0x%08x BTR_FD 0x%08x. Driver: src/ctucanfd_hw.c, not changed.\n",
        scenario, scen_name[scenario], tb_btr, tb_btr_fd);
#ifdef QNX_EXP_SSP
    say("QNXSIM EXPERIMENT on: QNX_EXP_SSP (scenario 3 writes SSP_CFG, extra INFO reads)\n");
#endif
#ifdef QNX_EXP_MODEWAIT
    say("QNXSIM EXPERIMENT on: QNX_EXP_MODEWAIT (two discarded MODE reads after every MODE write)\n");
#endif
#ifdef QNX_EXP_DRVBT
    {
        ctucan_bt_t nb, db;
        int rc;

        memset(&nb, 0, sizeof(nb));
        memset(&db, 0, sizeof(db));
        rc = drvbt_bt(&nb, &db);
        say("QNXSIM EXPERIMENT on: QNX_EXP_DRVBT (scenario 3 at the driver default bit timing, ctucan_bt_calc rc %d: "
            "nominal brp %u prop %u ph1 %u ph2 %u sjw %u, data brp %u prop %u ph1 %u ph2 %u sjw %u; "
            "TEST_NODE gets the same words; one extra CAN FD frame without BRS; extra INFO reads)\n", rc,
            (unsigned)nb.brp, (unsigned)nb.prop, (unsigned)nb.ph1, (unsigned)nb.ph2, (unsigned)nb.sjw,
            (unsigned)db.brp, (unsigned)db.prop, (unsigned)db.ph1, (unsigned)db.ph2, (unsigned)db.sjw);
    }
#endif
    if (pthread_create(&worker, NULL, worker_main, NULL) != 0) {
        return -2;
    }
    worker_live = true;
    return 0;
}

int32_t qnx_next(int32_t timeout_ticks)
{
    struct timespec until;
    int32_t kind = QN_TIMEOUT;

    /* timeout_ticks is a wall clock limit in whole seconds, there to catch a deadlock */
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += timeout_ticks > 0 ? timeout_ticks : 1;
    pthread_mutex_lock(&mu);
    for (;;) {
        if (mb.state == MB_REQ) {
            mb.state = MB_TAKEN;
            kind = mb.kind;
            break;
        }
        if (worker_done && mb.state == MB_IDLE) {
            kind = QN_DONE;
            break;
        }
        if (pthread_cond_timedwait(&cv_req, &mu, &until) == ETIMEDOUT) {
            break;
        }
    }
    pthread_mutex_unlock(&mu);
    if (kind == QN_DONE && worker_live) {
        pthread_join(worker, NULL);
        worker_live = false;
        say("QNXSIM END scenario %d: %d checks, %d differ (%d on the fake core list), %d printed only; %d reads, %d writes, %d requests to the bus side\n",
            scenario_no, n_checks, n_diffs, n_fake_diffs, n_info, n_rd, n_wr, n_sync);
    }
    return kind;
}

int32_t qnx_arg(int32_t i)
{
    int32_t v;

    pthread_mutex_lock(&mu);
    v = (int32_t)(i == 0 ? mb.a : i == 1 ? mb.b : mb.c);
    pthread_mutex_unlock(&mu);
    return v;
}

int32_t qnx_reply(int32_t v)
{
    pthread_mutex_lock(&mu);
    mb.reply = (uint32_t)v;
    mb.state = MB_REPLY;
    pthread_cond_signal(&cv_rep);
    pthread_mutex_unlock(&mu);
    return 0;
}

/* Checks that differ, so the VHDL side can end the test with an error. A flag of the fake core
 * list is also counted here: the selftest has its own view through qnx_stats(). */
int32_t qnx_failures(void)
{
    return n_diffs;
}

void qnx_set_poll_limit(int32_t n)
{
    poll_limit = n > 0 ? n : 1;
}

void qnx_stats(int *checks, int *diffs, int *fake_diffs, int *accesses)
{
    *checks = n_checks;
    *diffs = n_diffs;
    *fake_diffs = n_fake_diffs;
    *accesses = n_rd + n_wr;
}

/* NVC loads this file as a plugin; it has no VHPI startup work, only VHPIDIRECT functions. */
void (*vhpi_startup_routines[])(void) = { NULL };

/* ---------- PREDICTIONS.md ---------- */

void qnx_print_predictions(FILE *f)
{
    fprintf(f,
        "# Predictions for the RTL simulation (written before any run)\n\n"
        "Source: results/sim-s0/TABLE.md (documents only) and sim/rtl/checks.def. This file is printed by\n"
        "`selftest -p` from the same table that the bridge checks against, so the two cannot differ.\n"
        "Nothing here was simulated. The RTL is the CTU CAN FD core at tag v2.7 (commit\n"
        "b76a8888ecd10d2a1f38590eadfc8a3dc2394b48), target tb_rtl_medium_asic_max_feature.\n\n"
        "How to read a row: the check passes when (RTL value and mask) equals the driver expectation.\n"
        "The QEMU 6.2 column is from docs/DESIGN.md section 1. \"Fake core\" is 1 when the host selftest\n"
        "must agree with the row. A mismatch of the RTL against the driver is recorded as it is;\n"
        "the driver is not changed.\n\n"
        "Flags as in TABLE.md: DIS = datasheet and driver (or datasheet and itself) disagree. NOTEST = no\n"
        "CTU test found by name. CFG = depends on the core build. INFO = printed, not judged.\n\n"
        "| # | Scenario | Check | Table rows | What is checked | Datasheet | CTU test | Prediction for the RTL | Driver expects | QEMU 6.2 | Fake core | Flag |\n"
        "|---|---|---|---|---|---|---|---|---|---|---|---|\n");
    for (int i = 0; i < CHK_COUNT; i++) {
        const chk_t *c = &tbl[i];
        char ex[80];

        if (c->mask == 0) {
            snprintf(ex, sizeof(ex), "printed only");
        } else if (dynamic(i)) {
            snprintf(ex, sizeof(ex), "the word the driver wrote");
        } else if (c->e1 != c->e2) {
            snprintf(ex, sizeof(ex), "0x%x or 0x%x (mask 0x%x)", c->e1 & c->mask, c->e2 & c->mask, c->mask);
        } else {
            snprintf(ex, sizeof(ex), "0x%x (mask 0x%x)", c->e1 & c->mask, c->mask);
        }
        fprintf(f, "| %d | %d %s | %s | %s | %s | %s | %s | %s | %s | %s | %d | %s |\n", i + 1, c->scen,
                scen_name[c->scen], c->name, c->rows, c->what, c->ds, c->ctu, c->pred, ex, c->qemu, c->fake,
                c->flag);
    }
    fprintf(f, "\nChecks: %d.\n", CHK_COUNT);
}

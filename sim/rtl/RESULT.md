# Result: the driver's hardware layer on a simulation of the core's RTL

This file reports what was run and what came out. `PREDICTIONS.md` was written before any run and was not changed afterwards.

## What ran

- Driver file under test: `src/ctucanfd_hw.c`, not changed, built with `-DCTUCAN_HW_EXTERN_IO`.
- RTL: CTU CAN FD core, tag `v2.7`, commit `b76a8888ecd10d2a1f38590eadfc8a3dc2394b48`, inside the core's own VHDL test bench. Feature test target `tb_rtl_medium_asic_max_feature`, top target `tb_ctu_can_fd_rtl_vunit`.
- Tools: NVC 1.20.1, VUnit 5.0.0.dev17, from the image `ghcr.io/selosys/digital-simulation@sha256:2c62602b0d92f64c3a0658a4e4a5f331892f18d951668b10953ea80a262bedff`. The bridge was built with GCC 8.5.0.
- Eight scenarios, 72 entries. 70 of them compare a value read from the RTL with the value that the driver expects. The other 2 are printed for information and have no expected value.

## Result of the plain run

All eight scenarios ran to their end.

| Scenario | Agree | Differ | Printed only |
|---|---|---|---|
| 1 identify and reset | 5 | 0 | 1 |
| 2 start with the bench's bit timing | 13 | 0 | 0 |
| 3 send | 9 | 2 | 0 |
| 4 four buffers at once | 5 | 0 | 0 |
| 5 receive | 12 | 0 | 0 |
| 6 overrun | 4 | 0 | 0 |
| 7 errors, bus-off and recovery | 12 | 0 | 1 |
| 8 stop | 7 | 1 | 0 |
| Total | 67 | 3 | 2 |

Of the 70 checks that have an expected value, 67 agree and 3 differ. The two checks that are printed only have no expected value, and their lines carry no value either: the bridge prints them through a mask of 0. The 3 differences come from two causes. Both are described below, and each was tested by one more run. A further run repeated scenario 3 at the driver's own default bit timing. There the frame of difference 1 was sent, and both of its checks agree.

## Difference 1: a CAN FD frame with bit rate switch is not sent (checks C3_F3 and C3_TOK)

Scenario 3 sends four frames: a classic frame of 8 bytes, a classic frame with an extended identifier, a remote frame, and one CAN FD frame of 64 bytes with bit rate switch. The first three were sent and were seen bit exact by the second node. The fourth failed, so 3 of the 4 buffers ended with TX OK, where the driver expects 4.

The bench uses its own bit timing, which the bridge reads from the core. Its data bit lasts 5 clock cycles. The driver's own check, `ctucan_bt_check`, refuses a bit of fewer than 8 cycles, and the driver's default data bit lasts 50 cycles. So this frame ran at a timing that the driver itself would not set.

The driver never writes SSP_CFG, the configuration of the secondary sample point. After the soft reset, word 0x80, whose upper half is SSP_CFG, reads `0x000a0000` (read back in the run with `EXP=drvbt`, see below). The value that the bench sets for its own timing is `0x00030000`.

Test: the build switch `EXP=ssp` makes scenario 3 write the bench's own value of SSP_CFG between reset and start. The write is done by the scenario and is marked as an experiment. The driver is not changed. With it, both checks agree and scenario 3 passes.

What this shows: at the bench's data bit of 5 cycles, the frame needs a setting that the driver does not write. Why the core's reset value fails here was not traced. QEMU 6.2 models no bit timing, so it cannot show this at all.

## Scenario 3 at the driver's default bit timing

Test: the build switch `EXP=drvbt` makes scenario 3 build its configuration with `ctucan_bt_calc` and the driver's defaults (`src/dev-can-ctucanfd.c` lines 1371 to 1375: a clock of 100 MHz, 500 kbit/s nominal, 2 Mbit/s data, sample points 875 and 750 per mille). `ctucan_bt_check` accepts both results. The words are BTR `0x3020ca96` and BTR_FD `0x60098913`. The scenario gives the same two words to the second node before the driver starts the core, and the second node read them back. Nothing writes SSP_CFG. The driver is not changed.

Result: all 11 checks of scenario 3 agree. The CAN FD frame of 64 bytes with bit rate switch was sent and was seen bit exact by the second node (C3_F3), and all four buffers ended with TX OK (C3_TOK reads 4). One more frame, CAN FD with 64 bytes and no bit rate switch, was also sent and seen bit exact. It is printed as `QNXSIM EXP INFO` lines and is not among the 72 checks. After both frames the error counters read 0.

What this shows: at the driver's default bit timing, the reset value of SSP_CFG is enough for a frame with bit rate switch in this bench. So difference 1 belongs to the bench's data bit of 5 cycles, a timing that the driver's own check refuses. This run covers scenario 3 only. With this switch the job runs the two smoke tests and scenario 3.

## Difference 2: one interrupt status bit is set after stop (check C8_INTSTAT)

After `ctucan_hw_stop` the driver expects that the interrupt status reads 0. The RTL returned `0x400`. In the simulation, the write that disables the core and the write that clears the interrupt status reach the core one clock apart. In the RTL, when a set and a clear of this bit come in the same cycle, the bit stays set (`int_module.vhd` lines 165 to 170 at v2.7).

Test: the build switch `EXP=modewait` adds two reads after every write to the mode register, so that the next write comes later. With it, the check agrees and scenario 8 passes.

What this shows: the difference needs two register writes that are one clock apart. The bridge sends one access right after the other. The driver puts no read between these two writes, so on a real system the gap depends on the host bus. The effect is one status bit. No interrupt fires, because the interrupt enable register is 0 at that point (check C8_ENA_CLR agrees), and `ctucan_hw_start` clears the interrupt status before it enables the core.

## What was changed between the first run and this one

The first complete run showed 6 differences and stopped scenario 7 early. Three of the differences and the early stop were faults of the test. The driver did not cause them. They were fixed in `bridge.c` only:

- The core carries out a buffer command two clock edges after the write. Three checks (C3_RDY, C3_TXCE, C4_ALLRDY) read the buffer state too early. Before each of them the test now does two reads and does not use their values. On a direct register bus with no delay, the same early read would see the old state on hardware too.
- Scenario 7 forced the error counter through the core's test mode while a frame was being sent. The driver never uses the test mode. The scenario now forces the counter only when no frame is on the bus. One check became narrower through this: C7_TBFBO now checks buffers that are set Ready after bus-off, not buffers that were Ready at the moment of bus-off. Bus-off is reached through the test mode, not through error frames.

No expected value in `checks.def` was changed, and nothing in `src/` was changed. `WORKLOG.md` lists each change with the lines of the RTL that justify it.

## What this does not show

It does not show that the QNX driver runs on hardware. The limits are listed in `README.md` under "What it does not prove". The result holds for one commit of the core, one configuration and one test bench. Scenarios 2 and 4 to 8 ran at the bench's bit timing only. The driver's default bit timing was simulated for scenario 3 only, at one pair of bit rates.

## Repeat it

```
sbatch sim/rtl/run.sbatch                              # the plain run
sbatch --export=ALL,QNX_EXP=ssp sim/rtl/run.sbatch       # experiment for difference 1
sbatch --export=ALL,QNX_EXP=modewait sim/rtl/run.sbatch  # experiment for difference 2
sbatch --export=ALL,QNX_EXP=drvbt sim/rtl/run.sbatch     # scenario 3 at the driver's default bit timing
```

The published job file differs from the one that ran in how it sets the work folder. It was syntax-checked with `bash -n` and was not run again on the cluster.

Every check prints one line that starts with `QNXSIM CHECK`. The summary step counts them.

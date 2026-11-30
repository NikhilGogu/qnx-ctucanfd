# Second-machine runs, 30 Nov 2026

Two runs on a second machine, each from a clean clone: in the afternoon the README, the full suite and the codelab as written; in the evening the codelab with its pin moved to `3d86671`, and a recorded kill and restart. Counts only: where a quoted line held a measured time, it reads `[time cut]`.

| | |
|---|---|
| Commits | afternoon: `3d86671` (main on 30 Nov 2026). Evening: the codelab text of `fb26d1f`, with its `git checkout` line changed to `3d86671`. The driver, tools, scripts and tests are the same at both commits; `fb26d1f` changed only README.md, docs/TESTS.md and two codelab files |
| Machine | 8-core x86_64 cloud virtual machine with KVM, Ubuntu 22.04.5 LTS, Linux 6.8, QEMU 6.2.0 (Ubuntu package; `-device help` lists `ctucan_pci`), libvirt 8.0.0, can-utils 2020.11.0, Python 3.10.12 |
| QNX | SDP 8.0: `qcc` 12.2.0 for x86_64, `sys/can_dcmd.h` and `libcan.a` present, `mkqnximage` |
| Guests | made fresh with `mkqnximage` as the README and the codelab say: `QNX noname 8.0.0 2026/06/05-16:26:03EDT x86pc x86_64`; `pidin info`: 2 processors, 1023 MB |
| Installed for the runs | afternoon: nothing. Evening: the machine had booted a newer kernel, so the codelab's `apt install` line added `linux-modules-extra` for it (answered yes) |

## The driver killed and restarted

The evening session on node 1, with node 2 also on the bus, in the order typed. ecu-sim ran with `-p 500000` (one telemetry frame every 500 ms) so that the frames can be read on screen. The right column names the code behind each line.

| Seen | Code |
|---|---|
| `pidin -p dev-can-ctucanfd irqs`: vector `0xa` with a `=PULSE` event under pid 1769490, thread 2; nothing under 1781780 | src/dev-can-ctucanfd.c, `attach_irq()`: `can_resmgr_attach_intr()` with the pulse code `PULSE_CODE_IRQ`. Each interrupt reaches the driver as that pulse in `cb_event()`, which ends with `finish_pulse()` and its `InterruptUnmask()`. 1781780 is the driver's timer helper process, forked at start by `ctucan_timer_init()` (src/ctucanfd_timer.c) |
| host `candump -x`: `TX B -  18F  [64]` frames from ecu-sim on node 1, 64-byte CAN FD with BRS | tools/ecu-sim.c, `main()`: bytes 0 to 3 of each frame carry a sequence number, one per period |
| `slay -s KILL dev-can-ctucanfd` | |
| `ctucan-supervisor: driver pid 1769490 died` | tools/ctucan-supervisor.c, `main()`: the pulse registered with `procmgr_event_notify(PROCMGR_EVENT_PROCESS_DEATH)` ends `MsgReceivePulse()`, and `alive()` finds the pid gone |
| `ctucan-supervisor: driver pid 2158610 ready (/dev/can1/tx1 answers GET_INFO)` | the same loop in `main()`: `posix_spawn()` starts a new driver as an ordinary process, and `probe()` opens /dev/can1/tx1 and sends `CAN_DEVCTL_GET_INFO` |
| `pidin -p dev-can-ctucanfd irqs`: vector `0xa` under pid 2158610, thread 2, and under no other pid; 1769490 is not listed | the new process ran src/dev-can-ctucanfd.c `main()` from the start: `can_resmgr_init()`, `devices_init()` (`can_resmgr_create_device()` for /dev/can1/rx0 and /dev/can1/tx1), `attach_irq()`, `can_resmgr_start()` |
| telemetry on the host: 75 frames, seq 1 to 76; seq 45 is missing, the frame in flight at the kill; the next frame carries 46 | tools/ecu-sim.c, `reopen()`: retries `open()` until a driver answers; a period whose frame is lost moves the sequence on |
| `slay ecu-sim`, so that my-node is the only reader of /dev/can1/rx0, as in the codelab | |
| host `cansend vcan0 2A0#33`, answered `2A8 [2] 04 33` | codelab/my-node.c, `main()`: reply byte 0 is `++count`, byte 1 the request's first byte |
| `slay -s KILL dev-can-ctucanfd`; `driver pid 2158610 died`, `driver pid 2334738 ready` | as above |
| host `cansend vcan0 2A0#44`, answered `2A8 [2] 05 44`; my-node: `driver is back, reopened /dev/can1/rx0 and /dev/can1/tx1`, then `request 5, byte 44, reply on 2A8` | codelab/my-node.c, `open_both()`: when a `devctl()` fails, close both devices and open them again until a driver answers; the count carries on at 5 |

The same steps in the codelab walk below gave pid 1077268, then 1171474 with vector `0xa` under 1171474 only, and `412 frames, seq 207..619, 1 missing`. In the afternoon's two-node run the supervisor started 1220626 after 1044500, and `slay -s KILL` named `1044500 1056786`: the driver and its timer helper.

## Codelab walk with the pin at 3d86671 (evening)

codelab/qnx-canfd-qemu.md as it is at `fb26d1f`, every block in order in a fresh `~/canfd-lab`, with the `git checkout` line (codelab line 131) changed to `3d86671b82062c43e098befba0e6084a6ad63a28`. 13 of the 13 "Check:" lines held:

| Step | Check |
|---|---|
| Get the code | `ls build/x86_64` lists the seven programs |
| Create the virtual CAN bus | `vcan0` `mtu 72`, UP |
| Start a target | `core0 DEVICE_ID=0xcafd VERSION=2.2 (raw 0x0202cafd) OK` |
| Start the driver | `ls /dev/can1`: `rx0`, `tx1` |
| First frames | terminal 2: `TX B -  123  [64]  00 01 ... 3F`; the reader printed `456  [16]  C0 ... CF` and `1ABCDEF0  [04]  DE AD BE EF`; `stats: tx 2 rx 2 irq 4 (rx 2 tx 2)` |
| Simulated ECU | five 64-byte frames on 18F, byte 0 `0C` to `10`; `7DF 02 01 5B` answered by `7E8 03 41 5B CC` |
| Kill the driver | `died`, then `ready` with a new pid; `412 frames, seq 207..619, 1 missing`; vector `0xa` under the new pid only |
| Second node | `tester: PASS`: 1,043 telemetry frames, missing 0; echo 1,000 sent, 1,000 answered, lost 0; diag 10 of 10. Terminal 2: 1,000 frames on 1E0 and 1,000 on 1E8, all `[64]` with `B` |
| Check your lab in one command | four lines, each `PASS` |
| Write your own CAN node | `my-node: opened`; `2A8 [2] 01 11`; then `2A8 [2] 02 22` and `driver is back, reopened` |
| Clean up | `pgrep` printed nothing |

With the pin at `3d86671`, the sentence at codelab line 701, "The commit you checked out above does not have it", no longer holds: `3d86671` has `codelab/my-node.c`, the same program as the codelab's.

## Full suite: 44 PASS (afternoon)

```
slay ecu-sim     # on node 1, left running from the two-node run
TARGETS=~/accept/targets JUNIT=results.xml QTARGET=scripts/qtarget-lite.sh scripts/test-suite.sh tc vcan0 tc2
```

Exit 0. 44 `PASS` lines (the gate test and 43 tests), 0 `FAIL`, 0 `SKIP`; `43 of 43 passed`; the JUnit file has 43 tests and 0 failures. One run.

The gate test: `64-byte CAN FD both ways, classic and 29-bit ids, 400/400 burst frames checked byte for byte`. The 43 tests: tx_lengths, rx_lengths, rtr, ids, write_path, extended_mailbox, readers, writers, rx_overflow, bidir, burst_batches, tx_order, devctl_sizes, timing, timestamp64, fd_flag_counts, spoofed_irq_pulse, fi_rejected_normal, sigterm, restart_under_load, supervisor_readiness, supervisor_hang, ecu_sim, two_nodes, fi_warn, fi_passive, fi_busoff_auto, fi_busoff_latch, fi_busoff_manual, fi_busoff_stuck_abort, fi_busoff_abort_notick, fi_txdelay, fi_tx_budget, fi_quiesce, fi_reset_retry, fi_reset_storm, fi_state_clear, fi_batches, fi_reader_budget, fi_reader_nowake, fi_tx_order, fi_tx_order_fixed, fi_rx_corrupt.

Counts from their lines: two_nodes 3,096 telemetry frames (64-byte CAN FD with BRS, seq 0 to 3095), CRC and sequence clean on node 2 and on vcan0, and 3,000 of 3,000 64-byte echo round trips; restart_under_load 3 kills; ecu_sim 3,032 telemetry frames, CRC and sequence clean; fi_tx_order 1,000 of 1,000 in order across 249 multi-buffer TX commands; fi_tx_order_fixed (the control with fixed buffer priorities) 996 order breaks in 1,000 frames.

## Two QNX nodes on one CAN FD bus (afternoon, README "Two QNX nodes")

Node 1 runs `/tmp/ctucan-supervisor -- /tmp/dev-can-ctucanfd` and `/tmp/ecu-sim`. Node 2 runs the driver and `/tmp/canfd-test tester /dev/can1/rx0 /dev/can1/tx1 30`. The host records `candump -t d -x vcan0`. Between the two rounds the driver on node 1 was killed with `slay -s KILL dev-can-ctucanfd`.

| | Round 1 | Round 2, after the kill |
|---|---|---|
| tester | `PASS` | `PASS` |
| telemetry 18F | 3,097 frames, seq 110 to 3206; missing 0, out_of_order 0, bad_crc 0, bad_len 0 | 3,097 frames, seq 3484 to 6580; missing 0, out_of_order 0, bad_crc 0, bad_len 0 |
| echo 1E0 to 1E8 | 3,000 sent, 3,000 answered; lost 0, bad 0, duplicate 0 | the same |
| diag 7DF to 7E8 | 30 sent, 30 answered | the same |
| unexpected, other, tx error | 0, 0, 0 | 0, 0, 0 |
| host `candump -x` | 9,205 frames: 3,145 on 18F, 3,000 on 1E0 and 3,000 on 1E8, all 64 bytes with `B`; 30 on 7DF and 30 on 7E8, 8 bytes without | 9,204 frames: 3,144 on 18F, 3,000 on 1E0, 3,000 on 1E8, all 64 bytes with `B`; 30 on 7DF, 30 on 7E8 |

## Build, host tests and Quickstart (afternoon)

| Command | Exit | Counts |
|---|---|---|
| `scripts/host-vcan.sh vcan0` | 0 | `vcan0` up, `mtu 72` |
| `source ~/qnx800/qnxsdp-env.sh && make` | 0 | 7 programs, 0 warnings |
| `make -C tests/host run` | 0 | 14 test programs, 0 failed in each. `test_txw_orders`: 311,040 sequences (depth 4, 12 events, 15 start states) |
| QNX `/tmp/canfd-test send /dev/can1/tx1 123 64` | 0 | host `candump -x vcan0`: `vcan0  TX B -  123  [64]  00 01 02 ... 3F` |
| host `cansend vcan0 456##1C0C1C2C3C4C5C6C7C8C9CACBCCCDCECF` | 0 | QNX `/tmp/canfd-test recv /dev/can1/rx0 1`: `/dev/can1/rx0  456  [16]  C0 C1 ... CF` |

## Codelab walk as written (afternoon)

codelab/qnx-canfd-qemu.md as it is at `3d86671`, every block in order in a fresh lab directory. Its pin builds `7502c47`. 13 of the 13 "Check:" lines held, the same as in the evening walk above; the second node's tester gave 1,095 telemetry frames, missing 0, and 1,000 of 1,000 echoes.

## Deviations

- Targets of the afternoon run in `~/accept/targets` through the README's `TARGETS`.
- The Quickstart's `scp` ran with `-o StrictHostKeyChecking=accept-new`, as answering yes at the host-key prompt would.
- Commands the README and the codelab give for a second terminal ran in the background with output to a file, and were stopped where the text says Ctrl+C.
- Evening: the codelab's pin moved to `3d86671`, as above; the codelab's optional `sudo ip link delete vcan0` was not run.
- Evening: two earlier starts of the walk were stopped, the first before the kernel module package was installed, the second because a second-terminal command ran in the same shell; each time the lab was deleted and `vcan0` removed, and the walk above started again from the first block.

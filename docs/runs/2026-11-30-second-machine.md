# Second-machine run, 30 Nov 2026

One run of the README and the codelab on a second machine, from a clean clone. Counts only: where a quoted line held a measured time, it reads `[time cut]`.

| | |
|---|---|
| Commit | `3d86671` (main on 30 Nov 2026). The driver, tools, scripts and tests are the same at `fb26d1f`, which changed only README.md, docs/TESTS.md and two codelab files |
| Machine | 8-core x86_64 cloud virtual machine with KVM, Ubuntu 22.04.5 LTS, Linux 6.8, QEMU 6.2.0 (Ubuntu package; `-device help` lists `ctucan_pci`), libvirt 8.0.0, can-utils 2020.11.0, Python 3.10.12 |
| QNX | SDP 8.0: `qcc` 12.2.0 for x86_64, `sys/can_dcmd.h` and `libcan.a` present, `mkqnximage` |
| Guests | made fresh with the README's `mkqnximage` line: `QNX noname 8.0.0 2026/06/05-16:26:03EDT x86pc x86_64`; `pidin info`: 2 processors, 1023 MB |
| Installed for the run | nothing: every package the README and the codelab name was already there |

## Build and host tests

| Command | Exit | Counts |
|---|---|---|
| `scripts/host-vcan.sh vcan0` | 0 | `vcan0` up, `mtu 72` |
| `source ~/qnx800/qnxsdp-env.sh && make` | 0 | 7 programs, 0 warnings |
| `make -C tests/host run` | 0 | 14 test programs, 0 failed in each. `test_txw_orders`: 311,040 sequences (depth 4, 12 events, 15 start states) |

## Quickstart

| On | Command | Seen |
|---|---|---|
| QNX | `/tmp/canfd-test send /dev/can1/tx1 123 64` | host `candump -x vcan0`: `vcan0  TX B -  123  [64]  00 01 02 ... 3F`, one 64-byte CAN FD frame with BRS (`B`) |
| host | `cansend vcan0 456##1C0C1C2C3C4C5C6C7C8C9CACBCCCDCECF` | QNX `/tmp/canfd-test recv /dev/can1/rx0 1`: `/dev/can1/rx0  456  [16]  C0 C1 ... CF` |

## Two QNX nodes on one CAN FD bus (README "Two QNX nodes")

Node 1 runs `/tmp/ctucan-supervisor -- /tmp/dev-can-ctucanfd` and `/tmp/ecu-sim`. Node 2 runs the driver and `/tmp/canfd-test tester /dev/can1/rx0 /dev/can1/tx1 30`. The host records `candump -t d -x vcan0`. Between the two rounds the driver on node 1 was killed with `slay -s KILL dev-can-ctucanfd`.

| | Round 1 | Round 2, after the kill |
|---|---|---|
| tester | `PASS` | `PASS` |
| telemetry 18F | 3,097 frames, seq 110 to 3206; missing 0, out_of_order 0, bad_crc 0, bad_len 0 | 3,097 frames, seq 3484 to 6580; missing 0, out_of_order 0, bad_crc 0, bad_len 0 |
| echo 1E0 to 1E8 | 3,000 sent, 3,000 answered; lost 0, bad 0, duplicate 0 | the same |
| diag 7DF to 7E8 | 30 sent, 30 answered | the same |
| unexpected, other, tx error | 0, 0, 0 | 0, 0, 0 |
| host `candump -x` | 9,205 frames: 9,145 with `B`, 60 without | 9,204 frames: 9,144 with `B`, 60 without |

## The driver killed and restarted

The lines below are from node 1, in order. The right column names the code that prints or causes each line.

Two QNX nodes run, above:

| Seen on node 1 | Code |
|---|---|
| `ctucan-supervisor: driver pid 1044500 ready (/dev/can1/tx1 answers GET_INFO) [time cut]` | tools/ctucan-supervisor.c, `main()`: `posix_spawn()` starts the driver as an ordinary process; `probe()` opens /dev/can1/tx1 and sends `CAN_DEVCTL_GET_INFO` |
| `slay -s KILL dev-can-ctucanfd` prints `1044500 1056786` | the driver and its timer helper process, which the driver forks at start (src/ctucanfd_timer.c, `ctucan_timer_init()`) |
| `ctucan-supervisor: driver pid 1044500 died [time cut]` | tools/ctucan-supervisor.c, `main()`: the pulse registered with `procmgr_event_notify(PROCMGR_EVENT_PROCESS_DEATH)` ends `MsgReceivePulse()`, and `alive()` finds the pid gone |
| `ctucan-supervisor: driver pid 1220626 ready (/dev/can1/tx1 answers GET_INFO) [time cut]` | the same loop in `main()` spawns a new driver and probes it |
| `pidin`: `1220626  1  tmp/dev-can-ctucanfd  10r RECEIVE` and `1220626  2  tmp/dev-can-ctucanfd  254i INTR`; 1044500 is not listed | src/dev-can-ctucanfd.c, `main()`: `can_resmgr_init()`, `devices_init()` (`can_resmgr_create_device()` for /dev/can1/rx0 and /dev/can1/tx1), `attach_irq()`, then `can_resmgr_start()` |
| `ecu-sim: diag rx reopened /dev/can1/rx0 after [time cut]` and `ecu-sim: telemetry reopened /dev/can1/tx1 after [time cut]` | tools/ecu-sim.c, `reopen()`: retries `open()` until a driver answers |
| the tester's round 2: `PASS`, counts as above | |

Codelab step "Kill the driver" (fresh lab, node 1, ecu-sim sending):

| Seen | Code |
|---|---|
| `driver pid 1253396 ready`, then `driver pid 1253396 died`, then `driver pid 1347602 ready` | tools/ctucan-supervisor.c, `main()`, as above |
| `pidin -p dev-can-ctucanfd irqs`: vector `0xa` with a `=PULSE` event under pid 1347602, thread 2; nothing under the new timer helper 1359894; 1253396 is not listed | src/dev-can-ctucanfd.c, `attach_irq()`: `can_resmgr_attach_intr()` with the pulse code `PULSE_CODE_IRQ`. Each interrupt reaches the driver as that pulse in `cb_event()`, which ends with `finish_pulse()` and its `InterruptUnmask()` |
| host, telemetry 18F across the kill: `413 frames, seq 2034..2447, 1 missing` | tools/ecu-sim.c, `main()`: bytes 0 to 3 of each frame carry the sequence number, one per period; a period whose frame is lost moves the sequence on |

Codelab step "Write your own CAN node" (`my-node` on node 1):

| Seen | Code |
|---|---|
| host: `2A0 [1] 11`, answered `2A8 [2] 01 11` | codelab/my-node.c, `main()`: reply byte 0 is `++count`, byte 1 the request's first byte |
| node 1: `slay -s KILL dev-can-ctucanfd`; supervisor: a new driver pid (1736722) ready | as above |
| host: `2A0 [1] 22`, answered `2A8 [2] 02 22`; my-node: `driver is back, reopened /dev/can1/rx0 and /dev/can1/tx1`, then `request 2, byte 22, reply on 2A8` | codelab/my-node.c, `open_both()`: when a `devctl()` fails, close both devices and open them again until a driver answers; the count carries on at 2 |

## Full suite: 44 PASS

```
slay ecu-sim     # on node 1, left running from the two-node run
TARGETS=~/accept/targets JUNIT=results.xml QTARGET=scripts/qtarget-lite.sh scripts/test-suite.sh tc vcan0 tc2
```

Exit 0. 44 `PASS` lines (the gate test and 43 tests), 0 `FAIL`, 0 `SKIP`; `43 of 43 passed`; the JUnit file has 43 tests and 0 failures. One run.

The gate test: `64-byte CAN FD both ways, classic and 29-bit ids, 400/400 burst frames checked byte for byte`. The 43 tests: tx_lengths, rx_lengths, rtr, ids, write_path, extended_mailbox, readers, writers, rx_overflow, bidir, burst_batches, tx_order, devctl_sizes, timing, timestamp64, fd_flag_counts, spoofed_irq_pulse, fi_rejected_normal, sigterm, restart_under_load, supervisor_readiness, supervisor_hang, ecu_sim, two_nodes, fi_warn, fi_passive, fi_busoff_auto, fi_busoff_latch, fi_busoff_manual, fi_busoff_stuck_abort, fi_busoff_abort_notick, fi_txdelay, fi_tx_budget, fi_quiesce, fi_reset_retry, fi_reset_storm, fi_state_clear, fi_batches, fi_reader_budget, fi_reader_nowake, fi_tx_order, fi_tx_order_fixed, fi_rx_corrupt.

Counts from their lines: two_nodes 3,096 telemetry frames (64-byte CAN FD with BRS, seq 0 to 3095), CRC and sequence clean on node 2 and on vcan0, and 3,000 of 3,000 64-byte echo round trips; restart_under_load 3 kills; ecu_sim 3,032 telemetry frames, CRC and sequence clean; fi_tx_order 1,000 of 1,000 in order across 249 multi-buffer TX commands; fi_tx_order_fixed (the control with fixed buffer priorities) 996 order breaks in 1,000 frames.

## Codelab walk

codelab/qnx-canfd-qemu.md as it is at `3d86671`, in a fresh lab directory, every block in order. Its pin builds `7502c47`. 13 of the 13 "Check:" lines held:

| Step | Check |
|---|---|
| Get the code | seven programs built |
| Create the virtual CAN bus | `vcan0` `mtu 72`, UP |
| Start a target | the probe printed `DEVICE_ID=0xcafd ... OK` for core0 |
| Start the driver | /dev/can1 lists rx0 and tx1 |
| First frames | `123 [64]` with `B` on the host; both frames read back byte for byte |
| Simulated ECU | five 64-byte frames on 18F counting up by one; the OBD-II request answered on 7E8 |
| Kill the driver | `died`, then `ready` with a new driver pid; the awk line counts more than 300 frames |
| Second node | `tester: PASS`: 1,095 telemetry frames, missing 0; 1,000 of 1,000 echoes, lost 0; 10 of 10 diag |
| Check your lab in one command | four lines, each starting with `PASS` |
| Write your own CAN node | `opened`; `01 11`; then `02 22` and `driver is back, reopened` |
| Clean up | `pgrep` printed nothing |

## Deviations

- Targets in `~/accept/targets` through the README's `TARGETS`.
- The Quickstart's `scp` ran with `-o StrictHostKeyChecking=accept-new`, as answering yes at the host-key prompt would.
- Commands the README and the codelab give for a second terminal ran in the background with output to a file.
- The codelab's optional `sudo ip link delete vcan0` was not run.

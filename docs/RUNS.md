# Run records

Each run of the driver and its tests on QNX that has a record in this repository, newest first. Counts only.

## 1 Dec 2026: main at the merge of #18

- Commit: `3849457`, the merge of pull request #18
- Machine: the second machine, as below; two fresh QNX 8.0.0 x86_64 guests, 2 CPUs and 1 GB each
- Commands: the README's Quickstart and "Two QNX nodes"; `scripts/test-suite.sh tc vcan0 tc2` with `JUNIT`; `make -C tests/host run`
- Counts: build 7 programs, 0 warnings; 44 PASS, 0 FAIL; two nodes: 3,095 telemetry frames clean, 3,000 of 3,000 echoes and 30 of 30 diag requests, before and after a SIGKILL of the driver; host tests: 14 programs, 0 failed
- Record: [runs/2026-12-01-merge-18.md](runs/2026-12-01-merge-18.md)

## 30 Nov 2026, evening: codelab with the pin at 3d86671; kill and restart on record

- Commit: the codelab text of `fb26d1f`, with its `git checkout` line changed to `3d86671`
- Machine: second machine, an 8-core x86_64 cloud virtual machine with KVM, Ubuntu 22.04.5, QEMU 6.2.0, QNX SDP 8.0; fresh QNX 8.0.0 x86_64 guests, 2 CPUs and 1 GB each
- Commands: codelab/qnx-canfd-qemu.md, every block in order; then the driver killed with `slay -s KILL dev-can-ctucanfd` and watched with `pidin irqs`, the supervisor log, `candump` and `my-node`
- Counts: 13 of 13 Checks. Interrupt vector `0xa` under the new driver pid only after the restart; ecu-sim telemetry seq 44, then 46; my-node `04 33`, then `05 44`
- Record: [runs/2026-11-30-second-machine.md](runs/2026-11-30-second-machine.md)

## 30 Nov 2026, afternoon: README, full suite, host tests, codelab as written

- Commit: `3d86671`
- Machine: the second machine, as above
- Commands: the README's Quickstart and "Two QNX nodes"; `scripts/test-suite.sh tc vcan0 tc2` with `JUNIT`; `make -C tests/host run`; codelab/qnx-canfd-qemu.md as written
- Counts: 44 PASS, 0 FAIL; two nodes: 3,097 telemetry frames clean, 3,000 of 3,000 echoes and 30 of 30 diag requests, before and after a SIGKILL of the driver; host tests: 14 programs, 0 failed; codelab: 13 of 13 Checks
- Record: [runs/2026-11-30-second-machine.md](runs/2026-11-30-second-machine.md)

## Earlier records

- Full suite runs by driver commit (`30fff05`, PR #7, PR #8): [TESTS.md](TESTS.md), section "Results on QNX 8.0, by driver commit"
- One recorded run on `c9c7745`, times cut: [test-results.txt](test-results.txt)
- The codelab dry runs of 3 and 4 Nov: [codelab/DRYRUN.md](../codelab/DRYRUN.md)

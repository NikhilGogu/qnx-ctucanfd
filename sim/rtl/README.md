# Simulation of the core's RTL

This folder runs the hardware layer of our driver (`src/ctucanfd_hw.c`) against a simulation of the RTL of the CTU CAN FD core. The driver file is not changed. It is built with `-DCTUCAN_HW_EXTERN_IO`, the same way as the host tests in `tests/host`. A small bridge (`bridge.c`) answers its register reads and writes. The answers come from the RTL, inside the core's own VHDL test bench (VUnit and NVC).

Status: the eight scenarios ran against the RTL. `RESULT.md` holds the result: 67 of 70 checks agree, and the 3 differences are described there with one more run each. One further run repeated scenario 3 at the driver's own default bit timing, and all of its checks agree. `PREDICTIONS.md` was written before the run and was not changed.

## What it proves

The hardware layer of the driver, the same file that runs on QNX, gives the right results on a simulation of the core's RTL at one pinned commit and one configuration. The scope is: probe, reset, start, TX fill and priority order, RX parsing, overrun, error, bus-off and recovery registers. It turns the lines of `docs/DESIGN.md` that say "checked only on the host fake core" into checks against the RTL. It also tests, from the RTL side, the table in `docs/DESIGN.md` that compares QEMU with silicon.

## What it does not prove

It does not show that the QNX driver runs on hardware. Not tested: `dev-can-ctucanfd.c` (interrupt thread, libcan, supervisor restart), QNX itself, the PCIe bridge and posted writes, interrupt timing, the physical bus and transceiver, other core versions or synthesis configurations, and gate-level or FPGA behaviour.

Four single register accesses of `dev-can-ctucanfd.c` have no function in `ctucanfd_hw.c`. The scenarios repeat them with the same constants and mark each one "replay of src/dev-can-ctucanfd.c:<line>": COMMAND.ERCRST, COMMAND.CDO, the write of 1 to clear in INT_STAT, and INT_ENA clear and set. So the driver file is not the only code that drives the registers in those places.

Wording for any public text: "simulation of the core's RTL". Do not write "real core" or "hardware".

## The RTL and its licence

The RTL is the CTU CAN FD core, tag `v2.7`, commit `b76a8888ecd10d2a1f38590eadfc8a3dc2394b48`, from https://github.com/Logic-Design-Services/CTU-CAN-FD. We do not copy any of it into this repository. It is cloned on the machine that runs the job. Its licence says:

> Permission is hereby granted, free of charge, to any person obtaining a copy of this VHDL component and associated documentation files (the "Component"), to use, copy, modify, merge, publish, distribute the Component for educational, research, evaluation, self-interest purposes. Using the Component for commercial purposes is forbidden unless previously agreed with Copyright holder.

This use is evaluation and research. Our files here are our own (Apache-2.0).

## The design in short

- The driver calls run in a second thread. Each register access becomes a request.
- The VHDL test (`qnx_seq_ftest.vhd`) takes each request through an NVC VHPIDIRECT function and does it with `ctu_read` or `ctu_write` on `DUT_NODE`. The value read goes back to the C thread.
- The test bench's `TEST_NODE` sends, acknowledges and checks frames on the same simulated bus.
- The reads stay adaptive (reset poll, RX_STATUS, RWCNT). A replay of a fixed trace could not do that.
- There are eight scenarios, one test name each (`qnx_seq_s1` to `qnx_seq_s8`): identify and reset; start with the test bench's bit timing; send; four buffers at once; receive; overrun; errors, bus-off and recovery; stop.
- Every check prints one line that starts with `QNXSIM CHECK`: the RTL value, the driver expectation and the QEMU 6.2 value, then OK, DIFF or INFO.
- A check that differs is recorded as it is. The driver is not changed to make it pass.

## Files

| File | Purpose |
|---|---|
| `checks.def` | The 72 checks. One table feeds the bridge, the selftest and `PREDICTIONS.md`. |
| `bridge.h`, `bridge.c` | Supplies `ctucan_rd` and `ctucan_wr`, runs the scenarios in a thread, prints the checks. |
| `selftest.c` | Serves the bridge with the fake core of `tests/host`. Host only. |
| `Makefile` | `make selftest` (Mac or Linux, any C11 compiler), `make bridge.so` (the plugin NVC loads). `EXP=ssp`, `EXP=modewait` or `EXP=drvbt` switches on one experiment (see the end of this file). |
| `qnx_seq_ftest.vhd` | The feature test in the form of the CTU test bench. Its header lists every assumption about the test bench API. |
| `PREDICTIONS.md` | One row per check, written before any run. Printed by `./build/selftest -p`. |
| `run.sbatch` | The Slurm job (the environment variable `QNX_EXP`, empty, `ssp`, `modewait` or `drvbt`, is passed to make and printed at step 0 and in the summary): versions, build, registration, a list of the VUnit test names, two smoke tests, then scenarios 2 to 8 (with `drvbt`, scenario 3 only). A scenario counts as passed only with its END line and the VUnit pass line; one that is cut short is reported as stopped early, not as DIFF. |
| `UPLOAD-MANIFEST.tsv` | Every file that goes to the cluster, with sha256 and size. |
| `WORKLOG.md` | Notes on what was read in the CTU repository and what each item found. |

## Run the selftest (no simulator needed)

```
make -C sim/rtl selftest
```

It must end with `selftest: PASS`. It shows that the eight scenarios run to the end with no deadlock, and that every check marked for the fake core agrees with it. It is not a test of the RTL.

## Run on the cluster

1. On the login node, once: pull the image and clone the CTU repository at the pinned tag.
   ```
   apptainer pull image/digital-simulation.sif docker://ghcr.io/selosys/digital-simulation@sha256:2c62602b0d92f64c3a0658a4e4a5f331892f18d951668b10953ea80a262bedff
   git clone --depth 1 --branch v2.7 https://github.com/Logic-Design-Services/CTU-CAN-FD ctu
   ```
2. Copy the files of `UPLOAD-MANIFEST.tsv` to `code/` with the same relative paths, and check the hashes.
3. From the work folder (the one that holds `code/`, `ctu/` and `image/`): `mkdir -p logs`, then `sbatch code/sim/rtl/run.sbatch`. The job takes the folder it is submitted from as its work folder. `QNX_SIM_ROOT` names another one.
4. Read the full log and the file of `QNXSIM` lines in `logs/`. Copy them back and delete the folder on the cluster.

The job stops with a message when the image or the clone is missing, when the clone is not the pinned commit, or when a registration anchor does not occur exactly once.

## Three experiment flags (off by default)

Three flags, set at compile time, let anyone repeat three experiments. Without a flag the build is the plain harness: the flags sit inside `#ifdef` blocks of `bridge.c`, and the plain build never sends the new request of the third one. `make` takes one flag at a time, and `bridge.c` stops the build if `ssp` and `drvbt` are both set.

- `-DQNX_EXP_SSP` (`make EXP=ssp`): scenario 3 writes the test bench value 0x00030000 to word 0x80 (SSP_CFG) between reset and start. This write is marked EXPERIMENT in the code and is not done by the driver. After frame 3 it also reads ERR_CAPT, REC_TEC and word 0x80 and prints them as `QNXSIM EXP INFO` lines. These lines are not among the 72 checks.
- `-DQNX_EXP_MODEWAIT` (`make EXP=modewait`): `ctucan_wr` in `bridge.c` makes two discarded reads of MODE after every write to MODE, so the next write reaches the core later. Nothing in `src/` changes.
- `-DQNX_EXP_DRVBT` (`make EXP=drvbt`): scenario 3 runs at the driver's own default bit timing, not at the test bench timing. The scenario builds the configuration with `ctucan_bt_calc`, the same call the driver makes. A new bus side request (`SY_SET_BT`) gives the same two words to `TEST_NODE` before the driver starts the core. Scenario 3 then sends one more frame: CAN FD, 64 bytes, no bit rate switch. Lines that start with `QNXSIM EXP INFO` print whether `TEST_NODE` saw it bit exact and the state of the buffer, and the reads of ERR_CAPT, REC_TEC and word 0x80 after frame 3 and after the extra frame, and of word 0x80 right after the reset. The driver and the experiment never write SSP_CFG. The 72 checks do not change. `run.sbatch` runs only the smoke tests and scenario 3 with this flag.

On the cluster: `sbatch --export=ALL,QNX_EXP=ssp code/sim/rtl/run.sbatch` (or `modewait` or `drvbt`). All builds print a `QNXSIM EXPERIMENT on` line at each scenario start.

## Open points before the run, and what the run settled

The run settled these points. The calls from VHDL into the bridge, the blocking call with the bridge thread, the replaced library in `run.py`, the test names and the registration anchors all held, because every scenario ran to its END line. The reset value of the SSP configuration was not enough at the bench timing (see `RESULT.md`, difference 1). It was enough at the driver's default bit timing (see `RESULT.md`, the section after difference 1). `C2_FS_INTEG` agreed and stays weak evidence. The list below is kept as it was written before the run.

- NVC passes a VHDL `integer` as a 32 bit int, and finds the VHPIDIRECT functions in a library given with `--load`.
- A blocking call into `bridge.so` works while the bridge runs its own thread.
- `test/run.py` line 83 loads a library from a submodule that a plain clone does not contain. `run.sbatch` replaces that path with `bridge.so` in the cluster copy only. Whether the rest of the run needs that library is not known.
- The core's reset value of the SSP configuration is enough for the CAN FD frame with bit rate switch. The driver never writes SSP.
- The bit timing of the test bench's data phase is below what `ctucan_bt_check` accepts. So the bridge reads BTR and BTR_FD from the core and decodes them. It does not call `ctucan_bt_calc`.
- The read of FAULT_STATE right after the enable (check `C2_FS_INTEG`) depends on timing. A pass or a miss there is weak evidence either way.
- The VUnit name of each test is `ctu_can_fd_tb.tb_top_ctu_can_fd.<name>` (from `add_config` in `test/run.py`). The job logs `run.py --list` and stops if a name is missing.
- VUnit stops the run at the first failed check or error of the test bench, so a failure inside the test bench library can cut a scenario short. Our test has one check after the END line, so one difference does not hide the rows before it.
- The tool versions in the image are printed by the first step. They are not known before.
- The registration anchors of the CTU files are as they were at `v2.7` when this was written.

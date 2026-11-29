# Worklog: sim/rtl (RTL co-simulation files)

Written after each item. Mac only. Nothing run on a cluster, nothing committed or pushed.

## Start
- Plan: plan/30-real-core-simulation.md, Item 3 (design), Item 4 (approvals), tree S0 to S6.
- Code freeze: nothing under src/ or tests/ is changed. Only sim/rtl/ is new.

## Item 1: CTU v2.7 read (done)
Clone: ctu-ref, a read-only clone outside this repository, tag v2.7, HEAD b76a8888ecd10d2a1f38590eadfc8a3dc2394b48 (checked). Read only. Nothing run from it, nothing copied. Paths below are relative to that clone.

### Licence (LICENSE:7-10)
"Permission is hereby granted, free of charge, to any person obtaining a copy of this VHDL component and associated documentation files (the "Component"), to use, copy, modify, merge, publish, distribute the Component for educational, research, evaluation, self-interest purposes. Using the Component for commercial purposes is forbidden unless previously agreed with Copyright holder."
- LICENSE:12-13: the notice stays in all copies. We copy no CTU file into our repo.
- LICENSE:23-25: note on Bosch CAN patents.
- LICENSE:29-65: parts from 2015-2020 are under MIT.
- Our use (research and evaluation of a driver against the RTL, no commercial use) fits the sentence.

### How a feature test is written and registered
- Template: test/main_tb/feature_tests/device_id_ftest.vhd. Lines 87-92 library and context lines, 94-98 package with `procedure <name>_ftest_exec(signal chn : inout t_com_channel)`, line 113 `ctu_read(r_data, DEVICE_ID_ADR, DUT_NODE, chn)`, line 115 `check_m(...)`.
- Registration, four places:
  1. test/slf_tb_common.yml: the .vhd file is listed before feature_test_list_pkg.vhd (line 179). device_id_ftest.vhd is line 113, the last ftest line 178.
  2. test/main_tb/agents/feature_test_agent/feature_test_list_pkg.vhd: a `use ctu_can_fd_tb.<x>_ftest.all;` line (lines ~80-261) and a dispatch branch `elsif (test_name = "<x>") then <x>_ftest_exec(channel);` (device_id at 320-321, last branch at 606, `else error_m("Unknown feature test name: ...")` after it).
  3. test/tlf_feature_and_reference.yml: an item `- name: <x>` (device_id at line 3). The file has no newline at its end.
  4. sim/ts_sim_config.yml: nothing to add. Targets use test_list_file test/tlf_feature_and_reference.yml.

### ctu_read, ctu_write, DUT_NODE, TEST_NODE
- test/main_tb/agents/feature_test_agent/feature_test_agent_pkg.vhd: t_feature_node 491 (DUT_NODE, TEST_NODE); ctu_write decl 759, body 2289; ctu_read decl 831, body 2360. The data width gives the access size. Offsets are 12-bit.
- Other calls we use: ctu_set_mode 1369, ctu_give_cmd 1409, ctu_get_status 1423, ctu_get_int_status 1438, ctu_get_fault_state 1530, ctu_set_err_ctrs 1654, ctu_get_txt_buf_state 1284, ctu_send_frame 1104, ctu_read_frame 1123, ctu_wait_frame_sent 1142, ctu_wait_bus_idle 1156, ctu_wait_err_active 1217, ctu_set_retr_limit 961, ctu_wait_sample_point 1830, compare_can_frames 1037, generate_can_frame 1005, t_ctu_frame 387, t_ctu_txt_buff_index 361 (1 to 8).
- Register addresses: src/packages/can_fd_register_map.vhd lines 86 (DEVICE_ID), 88 (MODE), 121 (RX_DATA), 123 (TX_COMMAND), 146 (TXTB1_DATA_1 = x"100"), 233 (TXTB4_DATA_1 = x"400").

### How CI runs one feature test
- test/run.py: `SIM_CFG_PATH` line 20; set_comp_options 51-65; set_elab_options 68-91; load_slf 94-112; load_tgt_tlf 115-175; main 178-213. Env VUNIT_SIMULATOR=nvc.
- Command form (README and CI): `./run.py tb_rtl_small_asic_max_feature ctu_can_fd_tb.tb_top_ctu_can_fd.tb_rtl_small_asic_max_feature.device_id -v`, run from the test/ folder.
- .gitlab-ci.yml has no GitHub workflow at v2.7 (no .github folder). Job build_compliance_lib is lines 43-54; run-docker-test uses a ghdl image from registry.gitlab.com.
- Pre-test flow: feature_test_agent.vhd 381-423 clears TXT memories, sets bit timing and SSP, sets retransmit limit 0 on both nodes, enables both, waits for error active, then calls exec_feature_test (line 423). Our test starts with the DUT enabled and retransmit limit 0.
- Pass and fail: test_controller_agent.vhd 267-300; result from ctu_vip_test_result; error_m and check_m in test/main_tb/pkg/tb_report_pkg_vunit.vhd 105-225.

### Foreign library: possible, with one blocker to handle
- NVC takes `--load=<plugin.so>` (manual: `--load` at line 159, VHPI and VHPIDIRECT at lines 1125-1275 of the NVC manual, read from a local copy).
- test/run.py:83 ALREADY passes `--load=main_tb/iso-16845-compliance-tests/build/Debug/src/cosimulation/libNVC_VHPI_COSIM_LIB.so` in nvc.global_flags for every run. This is a relative path in a submodule that is empty in the clone (the 23 Nov "Depublish compliance lib" effect is not needed to explain it: submodules are not cloned). If the file is missing, NVC may stop at elaboration, and CTU's own smoke test would fail too.
- Plan on the cluster copy only: build our bridge.so, put it at that path (it is a second `--load` of a library with the expected name; our test bench never calls the compliance code), or in the cluster copy change line 83 to our absolute path. Both are on the cluster clone, never in this repo. run.sbatch tries the first and reports what it did.
- The other `--load` is harmless: VHPIDIRECT symbols are resolved from any loaded library. This is unproven until the run.

### Other facts that shape the design
- tb_rtl_small has 2 TXT buffers. The driver uses 4 (flag D). Target: tb_rtl_medium_asic_max_feature (rx_buffer_size 128, txt_buffer_count 4).
- TB timing: nominal brp 1, prop 1, ph1 3, ph2 3, sjw 3. Data: brp 1, prop 0, ph1 2, ph2 2, sjw 2 (5 tq, below the driver's ctucan_bt_check minimum of 8). So the bridge reads BTR and BTR_FD from the DUT and decodes them; it does not use ctucan_bt_calc.
- Bus-off recipe: test/main_tb/feature_tests/fault_state_ftest.vhd 70-260 (TSTM, ctu_set_err_ctrs, ERCRST then 128*11 sample points).
- NVC integer maps to int32_t; use plain integer in foreign declarations, declare them impure.

## Item 2: bridge.c, selftest.c, Makefile (done)
- Files: bridge.c (mailbox, ctucan_rd and ctucan_wr, check table from checks.def, frame table, scenarios 1 to 8, PREDICTIONS printer), bridge.h (API), checks.def (72 checks), selftest.c, Makefile.
- Build with the system cc: `make -C sim/rtl selftest`. Flags as tests/host/Makefile plus -pthread. tests/host/fake_core.c is compiled with `-Dctucan_rd=fake_core_rd -Dctucan_wr=fake_core_wr`. Nothing under src/ or tests/ is changed.
- Result: selftest PASS. All eight scenarios run to the end, no deadlock, no timeout, every check marked for the fake core agrees with it. Checks that need a bus or the real state machine differ on the fake core, as expected; they are not marked for it. In the selftest the column named RTL is the fake core value.
- Fix made during the selftest: C8_INTSTAT is no longer marked for the fake core. The fake core sets RBNEI again while the FIFO holds a frame, and the driver does not flush the FIFO in stop. Whether ENA 0 flushes the FIFO is the question of C8_RX_FLUSH.
- Deviation from the plan: the scenarios call the public ctucan_hw_* functions, but four single accesses of src/dev-can-ctucanfd.c have no ctucan_hw_* function. They are replayed through ctucan_rd and ctucan_wr with the same constants, each marked "replay of src/dev-can-ctucanfd.c:<line>": COMMAND.ERCRST (523), COMMAND.CDO (770), INT_STAT write one to clear (771, 780, 873), INT_ENA clear and set (734 to 745). Line numbers re-checked with grep on 28 Nov. The checks that follow a replay say so in their text.
- bridge.so builds with -fPIC -shared (make bridge.so). It has a NULL-terminated vhpi_startup_routines.

## Item 3: qnx_seq_ftest.vhd (done, not compiled)
- File: qnx_seq_ftest.vhd. Package qnx_seq_ftest with eight procedures qnx_seq_s1_ftest_exec to qnx_seq_s8_ftest_exec, each calling run_scenario(n, chn). The foreign functions (qnx_begin, qnx_next, qnx_arg, qnx_reply, qnx_fr, qnx_failures) are declared with attribute foreign "VHPIDIRECT name" and a body inside the package body.
- It cannot be compiled on the Mac (no VHDL tool). The header of the file lists the assumptions A1 to A14 (test bench API, each with path and line) and N1 to N3 (NVC).
- Facts found while reading the agent package for it:
  1. compare_can_frames compares RWCNT (FTA:2863 to 2945). For a remote frame the file takes over the received RWCNT and prints it, so that check C5_RTR_RWCNT is the only place where it is judged.
  2. The test bench generates remote frames with DLC 0 and data length 0 (FTA:2748 to 2760). Ours has DLC 4. ctu_put_tx_frame writes data words from the DLC (FTA:3017 to 3027), so it writes four zero bytes into the buffer. The compare skips the data of remote frames.
  3. ctu_set_mode writes MODE with 16 bit accesses and reads SETTINGS first (FTA:3664 to 3770), so it keeps ENA. Test mode is set through ctu_get_mode and ctu_set_mode, not through a raw access.
  4. ctu_set_err_ctrs writes CTR_PRES in four steps (FTA:4484 to 4525).
  5. Target tb_rtl_medium_asic_max_feature has sup_parity true, reset_buffer_rams false and a simulated-time limit in its config (sim/ts_sim_config.yml:169 to 200).
- Registration in the cluster copy is done by run.sbatch with anchor lines that must each occur once: slf_tb_common.yml (after the ssp_last_crc_bit_error_2 line), feature_test_list_pkg.vhd (a use line after line 261 and eight branches after line 606), tlf_feature_and_reference.yml (after the device_id item). Each anchor was checked once against the read-only clone with grep.
- The run.py:83 blocker is handled in run.sbatch by replacing the --load path with our bridge.so in the cluster working copy (primary route). The second route, placing bridge.so at the old path, is not used: the old path is relative and its base folder is not known.

## Item 4: PREDICTIONS.md, run.sbatch, README.md (done)
- PREDICTIONS.md is printed by `./build/selftest -p` from checks.def: 72 rows, written before any run. Each row has the rows of results/sim-s0/TABLE.md it comes from (TABLE.md has 63 rows; some rows feed more than one check). One cell text was changed so that no cell holds a pipe character.
- run.sbatch: Slurm partition short, 4 CPUs, 8 GB, a job time limit; image pinned by digest. Steps: versions (nvc --version, VUnit version, pinned CTU commit), host build of bridge.so, working copy of the CTU clone with the test registered by anchor lines that must each occur once, smoke 1 (device_id), smoke 2 (qnx_seq_s1), scenarios 2 to 8, summary. The full log and a file of QNXSIM lines are kept in logs/. Smoke 1 failing ends the job with exit 10; scenario 1 without an END line ends it with exit 11. `bash -n` and shellcheck pass (only the info about the sourced env file). The insert function was tried on a copy of tlf_feature_and_reference.yml.
- README.md: what it proves and what it does not, in the words of plan Item 3, plus the licence sentence, the cluster steps and the list of what stays unproven.
- Correction made on re-check: line numbers of src/dev-can-ctucanfd.c in the bridge comments were one too high; they are 523, 770, 771, 780, 873 and 734 to 745 now.

## Item 5: UPLOAD-MANIFEST.tsv and scan (done)
- UPLOAD-MANIFEST.tsv lists 22 files with path, sha256 and bytes: 3 files of src/, 9 files of tests/host/shim/, 10 files of sim/rtl/. Paths are relative to the repository root. The manifest does not list itself (it cannot hold its own hash) and build/ is not listed.
- Scan of the 22 files for keys, tokens, passwords, .env, .ssh, .aws, .kaggle: no hits. Absolute home paths (/Users, /home, ~/, /private, /tmp): none. Emails: none. Em and en dashes: none.
- Time figures: one hit was removed from this file (a simulated-time limit of the test bench target). One remains by design: `#SBATCH --time` in run.sbatch is the job limit of the scheduler. It is not a measurement.
- run.sbatch holds no fixed path: the work folder is the folder the job is submitted from, or QNX_SIM_ROOT. The CTU repository URL is meant to be there.
- Hashes were computed after the last edit of any file listed. A later edit needs a new manifest.

## Audit fixes after Item 5 (done)
- run.sbatch: the VUnit name of a test was wrong. The bench has no run("...") cases. run.py does `tb.add_config(test["name"], ...)` at the end of load_tgt_tlf, and the test bench comes from `get_test_benches()[0]` of the library `ctu_can_fd_tb` (target top entity TB_TOP_CTU_CAN_FD). So the name is `ctu_can_fd_tb.tb_top_ctu_can_fd.<name>`, without the target name. VUnit itself is not on this Mac, so the naming rule of VUnit (library, entity, configuration) is from reading run.py and is proven only by the `--list` step on the cluster.
- run.sbatch: new list step runs `run.py $TARGET --list`, logs it, and stops (exit 12) if any of the nine names is missing. Each test now has its own log. run_test returns failure when the log has "No tests were run" or has no line `pass ctu_can_fd_tb.tb_top_ctu_can_fd.<name>`.
- run.sbatch summary: a scenario is passed only with its END line and the pass line. END without pass is "finished, N differ". No END line is "stopped early" and is not counted as DIFF.
- qnx_seq_ftest.vhd: VUnit stops at the first failed check_m or error_m (tb_report_pkg_vunit.vhd:185 to 209). The two error_m calls (unknown request code, no request from the driver thread) are now info_m lines "QNXSIM PROBLEM" plus a counter, so every CHECK row and the END line print first. The one check_m after the loop now covers both the differences and the problems. A13 in the header is changed to match. Rows are printed by bridge.c before that check, so no row hides behind a difference. A failure inside the test bench library can still stop a run early.
- bridge.c scenario 4: `tok = ...` was overwritten in each round. It is `tok +=` now, so C4_ALLTOK counts both rounds. checks.def: expected value 8 (4 per round), text changed. PREDICTIONS.md regenerated with `./build/selftest -p`; only row 34 changed.
- README.md: run.sbatch row and two lines of the unproven list changed.
- Selftest passes again (selftest: PASS). UPLOAD-MANIFEST.tsv regenerated.

## Cluster round 1 (job 599412 stopped at the list step)
- Error: KeyError '$CTU_TB_TOP_TARGET' in ctu-work/test/run.py. Every target of ts_sim_config.yml lists $CTU_TB_TOP_TARGET as its source list, and the variable was not set.
- Fix in run.sbatch: export CTU_TB_TOP_TARGET=tb_ctu_can_fd_rtl_vunit before the first run.py call. This is the value of .gitlab-ci.yml line 12 and the target of ts_sim_config.yml line 59 (RTL DUT and VUnit bench). The simple target of README.md line 199 has no VUnit.

## Cluster round 2 (job 599413 stopped after smoke 1)
- Result: steps 0 to 2 and the list step passed, all nine names are listed. device_id ran and VUnit printed "pass ... device_id" with "All passed!" (exit 0). The job still stopped with exit 10 because run_test did not find the pass line.
- Cause: VUnit puts colour codes around the word pass (ESC [ 32;1m pass ESC [ 0m), so the text "pass " followed by a space was not in the log.
- Fix in run.sbatch (run_test, one line and a comment): the colour codes and carriage returns are cut out with sed before the output goes to the logs. The search for the pass line, for the END line and for DIFF rows is unchanged.

## Harness changes after the first complete run
- bridge.c, new macro TX_SETTLE: two discarded reads of TX_STATUS. TX_COMMAND takes effect two clock edges after the write (txt_buffer_even.vhd:291-302, txt_buffer_fsm.vhd:210-214 and 374-383 of CTU v2.7), so a read 20 ns after the write could see the old state. Used in scn3 before C3_RDY, in scn3 after the TXCE command, and in scn4 before the TX_STATUS read of C4_ALLRDY. No expected value changed.
- bridge.c, scn7 part B: the test node acknowledges again right after C7_ABORT and the scenario waits for buffers 0 and 1 to read TX OK (poll for 0x44 under mask 0xff). Only then TEC is preset to 150 and to 300, so no frame is in flight at either preset. After C7_EWL the command TXCR 0x3 sets the two buffers Ready in bus off, and C7_TBFBO polls TX_STATUS for 0x66 instead of one read. The SY_NOACK 0 request of part C was moved up. Reason: the preset to 300 with buffer 0 locked left the arbitrator locked, and the lock after the recovery fired the two PSL assertions (tx_arbitrator_fsm.vhd:545-546, txt_buffer_fsm.vhd:445-446). The checks.def text of C7_TBFBO is not changed.
- bridge.c, two experiment blocks, off by default: QNX_EXP_SSP (scn3: write of 0x00030000 to word 0x80 before start, log-only reads of ERR_CAPT, REC_TEC and word 0x80, printed as QNXSIM EXP INFO lines) and QNX_EXP_MODEWAIT (ctucan_wr: two discarded MODE reads after every MODE write). Both print a QNXSIM EXPERIMENT line at each scenario start when on.
- Makefile: EXP= empty, ssp or modewait sets -DQNX_EXP_SSP or -DQNX_EXP_MODEWAIT; any other value is an error.
- run.sbatch: QNX_EXP from the environment goes to make as EXP=; printed at step 0 and in the summary; the job stops for any other value.
- Selftest: PASS with no flag, with EXP=ssp and with EXP=modewait. selftest.c, checks.def and PREDICTIONS.md are not changed (./build/selftest -p equals PREDICTIONS.md).

## Experiment drvbt
Mac only. Goal: scenario 3 at the driver's own default bit timing, behind -DQNX_EXP_DRVBT (make EXP=drvbt, QNX_EXP=drvbt), off by default. Nothing under src/ or tests/ changes. checks.def, PREDICTIONS.md and RESULT.md are not edited.
Items are written below after each one is done.

### Item 1: CTU v2.7 read again for the bit timing (done)
Clone: a new read-only clone in a scratch folder, tag v2.7, HEAD b76a8888ecd10d2a1f38590eadfc8a3dc2394b48 (checked). Only read. Nothing run from it. Paths are relative to that clone.
- Bit timing of a node: `ctu_set_bit_time_cfg(bus_timing t_ctu_bit_time_cfg, node, channel)`, declared test/main_tb/agents/feature_test_agent/feature_test_agent_pkg.vhd:888, body 2414-2448. It writes BTR_ADR and then BTR_FD_ADR with `ctu_write`. The record t_ctu_bit_time_cfg is at 367-378 (tq_nbt is the prescaler). The body reuses one `data` word for both writes, so bits 6, 12 and 18 of the nominal word stay in the FD word (those three bits do not exist in BTR_FD: can_fd_register_map.vhd:724-733 against 701-710). I write the two words directly with `ctu_write` instead, so the register content is exactly the driver's words.
- The node must be disabled: BTR, BTR_FD and SSP_CFG are `memory_reg_rw_lock` registers (control_registers_reg_map.vhd:1082, 1234, 2835-2850) and a write is dropped while the lock is on (memory_reg_rw_lock.vhd:103). Lock 2 is SETTINGS.ENA (memory_registers.vhd:558). Other feature tests do the same sequence: `ctu_turn(false, ...)`, `ctu_set_bit_time_cfg`, `ctu_turn(true, ...)`, `ctu_wait_err_active` (trv_delay_ftest.vhd:143-166, btr_fd_ftest.vhd:140-185). `ctu_turn`: FTA:2529-2548 (reads MODE word, sets ENA_IND, writes, reads back, plain assert). `ctu_wait_err_active`: FTA:3382-3398 (polls the fault state with a short fixed wait between reads, no limit of its own).
- How the bench sets the timing at the start: feature_test_agent.vhd:381-423: the same call for DUT_NODE and TEST_NODE with the generics of the target, then `ctu_set_ssp` on both, then retransmit limit, then enable.
- Target tb_rtl_medium_asic_max_feature, sim/ts_sim_config.yml:169-212: nominal brp 1 prop 1 ph1 3 ph2 3 sjw 3 (193-197); data brp 1 prop 0 ph1 2 ph2 2 sjw 2 (199-203); SSP source 0 and offset 3 (206-207); cfg_sys_clk_period (210), a 100 MHz clock, the same clock as the driver's default clk_hz; the generic `timeout` (176) is a VUnit watchdog on simulated time (tb_top_vunit_ctu_can_fd.vhd:453-454).
- What else depends on the bit time: (1) The transceiver delay of the bench is a fixed small value for both nodes (feature_test_agent.vhd:170-171), not tied to the bit time. (2) The poll count of `rx_at_test` in our VHDL (MAX_RX_POLLS 20000, each poll is three reads: RX_MEM_INFO, RX_POINTERS, RX_STATUS, FTA:3580-3602). A frame at the driver's timing lasts about 130000 clock cycles without BRS (about 650 bits at 200 cycles each) and about 40000 cycles with BRS, against 5 to 10 times shorter at the bench's timing. Each read costs a few clock cycles on the memory bus agent (memory_bus_agent/mem_bus_agent.vhd:344-412). So the poll budget could be too small for the extra frame. Fix in this task: the second argument of SY_RX_AT_TEST (always 0 before) becomes a multiplier of the poll budget, 0 or 1 meaning unchanged; only the drvbt build sends a larger number. (3) The VUnit watchdog: a failing frame costs the poll budgets of the bridge (200000 reads) and of rx_at_test; not changed here, see item 3. (4) `ctu_wait_err_active` after the enable waits for 11 recessive bits at the node's own bit time (200 cycles per bit at the driver's nominal timing): no problem.
- SSP: the word at 0x80 holds SSP_CFG in bits 31:16 (SSP_OFFSET 23:16, SSP_SRC 25:24: can_fd_register_map.vhd:1271-1274). CORRECTION of an older note: the reset value of the SSP configuration is NOT zero. It is offset 0x0A and source 0, measured delay plus offset (control_registers_reg_map.vhd:2835-2850 reset_value "00001010" and "00"; can_fd_register_map.vhd:1282-1283). So after the driver's soft reset the word at 0x80 should read 0x000A0000. The sentence "The soft reset clears it" in RESULT.md (difference 1) and its reading in WORKLOG Item 1 do not match these lines. RESULT.md is not edited in this task. The EXP INFO read of word 0x80 right after the reset settles it in the simulation.

### Item 2: default timing of the driver (done)
- src/dev-can-ctucanfd.c:1345-1349: clk_hz 100000000, bitrate 500000, dbitrate 2000000, sp 875 permille, dsp 750 permille. Lines 1394-1395: `ctucan_bt_calc(d->clk_hz, d->bitrate, d->sp, false, &d->cfg.nominal)` and `ctucan_bt_calc(d->clk_hz, d->dbitrate, d->dsp, true, &d->cfg.data)`. Written to the core by `ctucan_hw_start`, src/ctucanfd_hw.c:77-78, as `ctucan_bt_reg` (ctucanfd_hw.c:332-336). The driver also sets cfg.fd true (dev-can-ctucanfd.c:1392) and no retransmit limit unless -R.
- `ctucan_bt_calc` is src/ctucanfd_hw.c:285-330; `ctucan_bt_check` is 266-283. By hand and by a small program outside the repo that calls the unchanged ctucanfd_hw.c (`ctucan_bt_calc` and `ctucan_bt_check` both returned 0 for both phases):
  - nominal: brp 4, prop 22, ph1 21, ph2 6, sjw 6; 1 + 22 + 21 + 6 = 50 time quanta, so 200 clock cycles per bit; BTR word 0x3020ca96.
  - data: brp 1, prop 19, ph1 18, ph2 12, sjw 12; 50 time quanta, so 50 clock cycles per bit; BTR_FD word 0x60098913.
  - The bench's own data bit is 5 cycles (brp 1, 1 + 0 + 2 + 2 = 5), and `ctucan_bt_check` refuses anything under 8 quanta (ctucanfd_hw.c:279). The driver's data bit is ten times longer.
- The bench clock is 100 MHz (ts_sim_config.yml:210), the same as the driver default, so the cycle counts above hold without any conversion. The same register words are used in the bench.

### Item 3 and 4 (part): C side, Makefile (done)
- bridge.h: new request code SY_SET_BT = 7 (a = BTR word, b = BTR_FD word); the second argument of SY_RX_AT_TEST is documented as a poll budget factor (0 or 1: unchanged).
- bridge.c, all under QNX_EXP_DRVBT: scenario 3 builds its config with `ctucan_bt_calc` and the defaults above (`cfg_drvbt`, it starts from `cfg_tb` for fd and the retransmit limit, so only the two timing structs change); reads word 0x80 right after `ctucan_hw_reset`; after the reset it sends SY_SET_BT with the same two words, so TEST_NODE is on the driver's timing before the DUT starts; every SY_RX_AT_TEST of scenario 3 carries the factor 10; after frame 3 it reads ERR_CAPT, REC_TEC and word 0x80 (the guard of that block is now SSP or DRVBT); after the two checks C3_TOK and C3_TXCE it sends the extra frame 11 (CAN FD, extended id, 64 bytes, no BRS), prints bit exact yes or no and the end state of buffer 0, and reads ERR_CAPT, REC_TEC and word 0x80 again. Every scenario prints the `QNXSIM EXPERIMENT on: QNX_EXP_DRVBT (...)` line with the values from `ctucan_bt_calc`. The frame table has 12 entries in this build only.
- A restart before the extra frame: if buffer 0 is not empty or the DUT is not error active after frame 3 (a failed frame is retried without limit, so the DUT can end up error passive or bus off), the scenario stops the core, sets TEST_NODE again (this also clears its counters), and brings the core up again with `ctucan_hw_reset`, `ctucan_hw_start` and `wait_era`, as a driver restart would. It prints `restart before extra | yes` or `no`. Without it, the extra frame would be refused by a busy buffer exactly when frame 3 failed.
- The driver never writes SSP_CFG and this experiment does not either. The two builds QNX_EXP_SSP and QNX_EXP_DRVBT cannot be combined (#error).
- The checks are not changed: C3_F3 and C3_TOK now say whether the BRS frame passes at the driver's timing.
- Makefile: EXP=drvbt sets -DQNX_EXP_DRVBT; the error text lists the four values.

### Item 3 (rest) and 4: VHDL, run.sbatch, selftest, README (done)
- qnx_seq_ftest.vhd: constant SY_SET_BT = 7. New branch of the request loop: `ctu_turn(false)` on TEST_NODE, `ctu_write` of the two words to BTR_ADR and BTR_FD_ADR, a read back of both (a mismatch prints a QNXSIM PROBLEM line and counts as one problem), `ctu_turn(true)`, `ctu_wait_err_active`. `rx_at_test` takes a poll factor: the loop is `1 to MAX_RX_POLLS * poll_mult`. The caller passes b of SY_RX_AT_TEST when b is above 1, else 1, so every older caller gets the old budget. The header lists assumptions A15 to A21 with CTU file and line (ctu_turn, ctu_wait_err_active, the lock on ENA, the register addresses, the same order in two CTU tests, the BTR_FD layout, the RX buffer state read). One correction made while writing them: the lock file is src/memory_registers/generated/memory_reg_rw_lock.vhd, not src/can_core.
- run.sbatch: QNX_EXP accepts drvbt (the die text lists it). With drvbt the job runs the two smoke tests and scenario 3 only: `SCEN_LIST` is "3", else "2 3 4 5 6 7 8". The summary loop runs over `1 $SCEN_LIST`, so scenarios that were not asked for are not reported as stopped early. The timeout of the registration is not changed. `bash -n run.sbatch` is clean.
- selftest.c is not changed: its default branch answers 1 to SY_SET_BT.
- README.md: the heading is now "Three experiment flags", with a short entry for -DQNX_EXP_DRVBT. The Files rows of Makefile and run.sbatch and the line "On the cluster" name drvbt.
- Plain build unchanged: the output of ./build/selftest of the plain build is byte for byte equal to the output of the original bridge.c (saved before the edit), 98 lines. `./build/selftest -p` equals PREDICTIONS.md (diff empty). `make bridge.so EXP=drvbt` builds.
- Selftest on the fake core, each after `make clean`:
  - plain: selftest: PASS
  - EXP=ssp: selftest: PASS
  - EXP=modewait: selftest: PASS
  - EXP=drvbt: selftest: PASS
  The fake core shows DIFF rows for scenario 3 under drvbt (it has no bit timing); none of them is on the fake core list. The extra frame prints "bit exact | no" there for the same reason. This says nothing about the RTL.

### Assumptions that only the cluster run can prove
1. The VHDL still has never been compiled. The new branch and the new argument of rx_at_test are first compiled by NVC on the cluster. A15 to A21 are read from the CTU source, not run.
2. TEST_NODE re-integrates after SY_SET_BT: `ctu_wait_err_active` has no limit of its own, so a node that never reaches error active would stop at the VUnit watchdog.
3. The VUnit watchdog (the generic `timeout` of the target) is on simulated time. A frame at the driver's timing is much longer than at the bench's timing, and the 64 byte frame without BRS is about 130000 clock cycles. The poll factor of 10 and the watchdog may still be too small. The registration was not changed.
4. The word 0x80 right after the reset: the code reading of the CTU source says 0x000A0000. The simulation settles it.
5. The restart before the extra frame (stop, SY_SET_BT, reset, start) is only reached when frame 3 left a busy buffer or a node that is not error active.
6. Whether the driver's default timing lets frame 3 (BRS) and the extra frame (no BRS) pass is the question of the run. Either answer is recorded as it is.

## Line numbers of src/dev-can-ctucanfd.c
- The entries above were written against an earlier state of `src/dev-can-ctucanfd.c`. In this branch the same lines are one line lower: 227, 447, 524, 735 to 746, 771, 772, 781 and 874. The default values are at lines 1371 to 1375 and the two `ctucan_bt_calc` calls at lines 1422 and 1423. The comments in `bridge.c` and `RESULT.md` use the numbers of this branch. `src/ctucanfd_hw.c`, the file under test, is the same in both states.

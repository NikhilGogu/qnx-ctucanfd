--------------------------------------------------------------------------------
-- Copyright 2026 Yashaswin Sharma Puranik
-- SPDX-License-Identifier: Apache-2.0
--
-- Feature test in the form of the CTU CAN FD test bench (device_id_ftest.vhd).
-- It lets the driver file src/ctucanfd_hw.c (not changed, built into bridge.so)
-- run against the RTL of the core through ctu_read and ctu_write on DUT_NODE.
-- TEST_NODE is the other node on the bus. It sends, acknowledges and checks
-- frames when the driver asks for it.
--
-- NOT COMPILED. This file was written on a Mac that has no VHDL tool. The first
-- compile happens on the cluster. Every line below that names the test bench API
-- is an assumption taken from the CTU repository at tag v2.7 (commit
-- b76a8888ecd10d2a1f38590eadfc8a3dc2394b48). Paths are relative to test/ in that
-- repository. FTA = main_tb/agents/feature_test_agent/feature_test_agent_pkg.vhd.
--
-- @TestInfoStart
--
-- @Purpose:
--  Run the unchanged driver hardware layer against the RTL of the core.
--
-- @Verifies:
--  Eight scenarios, one test name each: qnx_seq_s1 to qnx_seq_s8. The checks, the
--  driver expectation and the QEMU 6.2 value of each are in checks.def and are
--  printed by bridge.c as lines that start with QNXSIM CHECK. With the experiment
--  flag -DQNX_EXP_DRVBT, scenario 3 runs at the driver's own default bit timing
--  and sends one more frame (request SY_SET_BT, assumptions A15 to A21).
--
-- @Test sequence:
--  @1. Read BTR and BTR_FD of the DUT (the test bench set them up).
--  @2. Start the scenario in bridge.so.
--  @3. Serve its requests: register read, register write, and bus side work.
--  @4. End with check_m on the number of checks that differ.
--
-- Assumptions (A1 to A21). None is proven until the cluster run.
--  A1  ctu_read(variable r_data, constant r_offset 12 bit, node, channel):
--      FTA:831. ctu_write(constant w_data, constant w_offset, node, channel):
--      FTA:759. A 32 bit vector gives a 32 bit access (FTA:759 to 764, 831 to 836).
--  A2  DUT_NODE and TEST_NODE are the values of t_feature_node: FTA:491.
--  A3  ctu_send_frame(frame, buf_nr 1 to 8, node, channel, variable outcome):
--      FTA:1104. It needs the buffer not Ready (FTA:3099 to 3108) and gives the
--      Set ready command itself (FTA:3114).
--  A4  ctu_read_frame(variable frame inout, node, channel, automatic_mode):
--      FTA:1123, body ends near FTA:3245. The frame must start from
--      SW_CAN_Frame_type_rst_val (FTA:445).
--  A5  ctu_wait_frame_sent(node, channel): FTA:1142.
--  A6  ctu_get_rx_buf_state(variable rv t_ctu_rx_buf_state, node, channel):
--      FTA:1326. rv.rx_frame_count is natural (FTA:271 to 280).
--  A7  ctu_get_mode (FTA:1383) and ctu_set_mode (FTA:1369) round trip the MODE
--      and SETTINGS words. The record fields used: acknowledge_forbidden and test
--      (FTA:161 to 182). ctu_set_mode writes MODE with 16 bit accesses and
--      keeps SETTINGS.ENA (FTA:3664 to 3770).
--  A8  ctu_set_err_ctrs(constant t_ctu_err_ctrs, node, channel): FTA:1654. Field
--      names rx_counter, tx_counter, err_norm, err_fd (FTA:257 to 262). It works
--      only while MODE.TSTM is set (same use as fault_state_ftest.vhd:70 to 260).
--  A9  ctu_wait_sample_point(node, channel, skip_stuff_bits): FTA:1830.
--  A10 compare_can_frames(A, B, comp_ts, variable outcome inout): FTA:1037.
--      It compares rwcnt and dlc and skips the data of remote frames
--      (FTA:2863 to 2945).
--  A11 dlc_to_rwcnt(dlc, variable rwcnt) and dlc_to_length: FTA:550, 535.
--  A12 BTR_ADR and BTR_FD_ADR are 12 bit constants:
--      src/packages/can_fd_register_map.vhd:97, 98.
--  A13 info_m and check_m exist as in main_tb/pkg/tb_report_pkg_vunit.vhd:
--      109, 121. error_m (117) is not used: error_m and a failed check_m both
--      stop the run at once (185 to 209), so this test has one check_m after
--      the loop and no other stop. A failure of the test bench library itself
--      can still stop the run early; the summary of run.sbatch reports that.
--  A14 The test starts with the DUT enabled and the retransmit limit 0
--      (main_tb/agents/feature_test_agent/feature_test_agent.vhd:381 to 423).
--      The driver soft resets the core in its first step, so the test bench
--      values of BTR and BTR_FD are read first and handed to the driver.
--
-- Assumptions for the request SY_SET_BT (A15 to A21). Only a bridge built with
-- -DQNX_EXP_DRVBT sends it. The plain build and the other experiments never do.
--  A15 ctu_turn(constant turn_on boolean, node, channel): FTA:945, body 2529
--      to 2545. It sets or clears the ENA bit at MODE_ADR and reads it back.
--  A16 ctu_wait_err_active(node, channel): FTA:1217, body 3382 to 3398. It
--      returns when the node reads fault state error active.
--  A17 BTR and BTR_FD can be written only while SETTINGS.ENA is 0:
--      src/memory_registers/generated/memory_reg_rw_lock.vhd:103 (the write
--      enable is off while the lock is on) and
--      src/memory_registers/memory_registers.vhd:558 (the lock follows ENA).
--  A18 The same order (turn off, write the timing, turn on, wait for error
--      active) is used by the CTU tests test/main_tb/feature_tests/
--      trv_delay_ftest.vhd:143 to 168 and btr_fd_ftest.vhd:140 to 204.
--  A19 The two words are written with ctu_write at BTR_ADR and BTR_FD_ADR (A12)
--      as 32 bit vectors (A1), not through ctu_set_bit_time_cfg. So the
--      registers hold exactly the words that the driver wrote to the DUT.
--      BTR_FD layout: src/packages/can_fd_register_map.vhd:724 to 733. The
--      request reads both words back and counts a mismatch as a problem.
--  A20 The bench's own start (A14) leaves TEST_NODE enabled with the bench
--      timing. SY_SET_BT is sent after the driver reset of the DUT and before
--      the driver start, so the bus is quiet while TEST_NODE integrates again.
--  A21 The RX buffer state read of ctu_get_rx_buf_state (A6, FTA:3580 to 3602)
--      is used for the end state of the extra frame. The poll budget of
--      rx_at_test is multiplied by the factor in b of SY_RX_AT_TEST (the frame
--      without bit rate switch is about ten times longer than the others).
--
-- Assumptions about NVC (manual copy, VHPIDIRECT chapter):
--  N1  INTEGER is a 32 bit int in a foreign call.
--  N2  A function with attribute foreign "VHPIDIRECT name" is found in a library
--      given with --load (bridge.so). The VHDL body is never run.
--  N3  The C side may block inside qnx_next while its own thread runs.
--
-- Constants of the frame record that are written as literals here, from the
-- comments in FTA:387 to 440: identifier type 0 base and 1 extended, frame
-- format 0 classic and 1 CAN FD, rtr 1 remote.
--------------------------------------------------------------------------------

Library ctu_can_fd_tb;
context ctu_can_fd_tb.ieee_context;
context ctu_can_fd_tb.rtl_context;
context ctu_can_fd_tb.tb_common_context;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

use ctu_can_fd_tb.feature_test_agent_pkg.all;

package qnx_seq_ftest is
    procedure qnx_seq_s1_ftest_exec(signal chn : inout t_com_channel);
    procedure qnx_seq_s2_ftest_exec(signal chn : inout t_com_channel);
    procedure qnx_seq_s3_ftest_exec(signal chn : inout t_com_channel);
    procedure qnx_seq_s4_ftest_exec(signal chn : inout t_com_channel);
    procedure qnx_seq_s5_ftest_exec(signal chn : inout t_com_channel);
    procedure qnx_seq_s6_ftest_exec(signal chn : inout t_com_channel);
    procedure qnx_seq_s7_ftest_exec(signal chn : inout t_com_channel);
    procedure qnx_seq_s8_ftest_exec(signal chn : inout t_com_channel);
end package;


package body qnx_seq_ftest is

    ---------------------------------------------------------------------------
    -- Functions of bridge.so. The numbers are the enums of bridge.h.
    ---------------------------------------------------------------------------
    impure function qnx_begin(scenario : integer; btr : integer; btr_fd : integer) return integer;
    attribute foreign of qnx_begin : function is "VHPIDIRECT qnx_begin";
    impure function qnx_begin(scenario : integer; btr : integer; btr_fd : integer) return integer is
    begin
        assert false report "bridge.so is not loaded" severity failure;
        return 0;
    end function;

    impure function qnx_next(timeout_s : integer) return integer;
    attribute foreign of qnx_next : function is "VHPIDIRECT qnx_next";
    impure function qnx_next(timeout_s : integer) return integer is
    begin
        assert false report "bridge.so is not loaded" severity failure;
        return 0;
    end function;

    impure function qnx_arg(i : integer) return integer;
    attribute foreign of qnx_arg : function is "VHPIDIRECT qnx_arg";
    impure function qnx_arg(i : integer) return integer is
    begin
        assert false report "bridge.so is not loaded" severity failure;
        return 0;
    end function;

    impure function qnx_reply(v : integer) return integer;
    attribute foreign of qnx_reply : function is "VHPIDIRECT qnx_reply";
    impure function qnx_reply(v : integer) return integer is
    begin
        assert false report "bridge.so is not loaded" severity failure;
        return 0;
    end function;

    impure function qnx_fr(n : integer; field : integer) return integer;
    attribute foreign of qnx_fr : function is "VHPIDIRECT qnx_fr";
    impure function qnx_fr(n : integer; field : integer) return integer is
    begin
        assert false report "bridge.so is not loaded" severity failure;
        return 0;
    end function;

    impure function qnx_failures return integer;
    attribute foreign of qnx_failures : function is "VHPIDIRECT qnx_failures";
    impure function qnx_failures return integer is
    begin
        assert false report "bridge.so is not loaded" severity failure;
        return 0;
    end function;

    -- What qnx_next returns (bridge.h)
    constant QN_RD      : integer := 1;
    constant QN_WR      : integer := 2;
    constant QN_SYNC    : integer := 3;
    constant QN_DONE    : integer := 4;

    -- Bus side work a scenario asks for (bridge.h)
    constant SY_RX_AT_TEST   : integer := 1;
    constant SY_SEND         : integer := 2;
    constant SY_NOACK        : integer := 3;
    constant SY_SET_TEC      : integer := 4;
    constant SY_RELEASE_TSTM : integer := 5;
    constant SY_WAIT_SP      : integer := 6;
    constant SY_SET_BT       : integer := 7;  -- only -DQNX_EXP_DRVBT sends it

    -- Fields of qnx_fr (bridge.h)
    constant FR_ID   : integer := 0;
    constant FR_DLC  : integer := 1;
    constant FR_EXT  : integer := 2;
    constant FR_RTR  : integer := 3;
    constant FR_FDF  : integer := 4;
    constant FR_BRS  : integer := 5;
    constant FR_LEN  : integer := 6;
    constant FR_DATA : integer := 16;

    -- Seconds without an answer from the worker thread before the test fails
    constant WORKER_TIMEOUT_S : integer := 600;

    -- Reads of the RX buffer state of TEST_NODE before the test gives up on a frame
    constant MAX_RX_POLLS : integer := 20000;

    ---------------------------------------------------------------------------
    -- Frame number n of the table in bridge.c as a frame of the test bench.
    ---------------------------------------------------------------------------
    procedure build_frame(
        constant n          : in    integer;
        variable f          : inout t_ctu_frame
    ) is
        variable len        : integer;
    begin
        f := SW_CAN_Frame_type_rst_val;
        f.identifier := qnx_fr(n, FR_ID);
        f.dlc        := std_logic_vector(to_unsigned(qnx_fr(n, FR_DLC), 4));
        if (qnx_fr(n, FR_EXT) = 1) then
            f.ident_type := '1';
        else
            f.ident_type := '0';
        end if;
        if (qnx_fr(n, FR_RTR) = 1) then
            f.rtr := '1';
        else
            f.rtr := '0';
        end if;
        if (qnx_fr(n, FR_FDF) = 1) then
            f.frame_format := '1';
        else
            f.frame_format := '0';
        end if;
        if (qnx_fr(n, FR_BRS) = 1) then
            f.brs := '1';
        else
            f.brs := '0';
        end if;
        len := qnx_fr(n, FR_LEN);
        f.data_length := len;
        if (f.rtr = '0') then
            for i in 0 to len - 1 loop
                f.data(i) := std_logic_vector(to_unsigned(qnx_fr(n, FR_DATA + i), 8));
            end loop;
        end if;
        dlc_to_rwcnt(f.dlc, f.rwcnt);
    end procedure;

    ---------------------------------------------------------------------------
    -- The TEST_NODE takes the next frame from its RX buffer and compares it with
    -- frame n. Returns 1 when it is bit exact, else 0.
    ---------------------------------------------------------------------------
    procedure rx_at_test(
        constant n          : in    integer;
        constant poll_mult  : in    integer;
        signal   chn        : inout t_com_channel;
        variable ok         : out   integer
    ) is
        variable expected   : t_ctu_frame;
        variable got        : t_ctu_frame;
        variable rx_state   : t_ctu_rx_buf_state;
        variable same       : boolean;
        variable seen       : boolean := false;
    begin
        ok := 0;
        build_frame(n, expected);
        for i in 1 to MAX_RX_POLLS * poll_mult loop
            ctu_get_rx_buf_state(rx_state, TEST_NODE, chn);
            if (rx_state.rx_frame_count > 0) then
                seen := true;
                exit;
            end if;
        end loop;
        if (not seen) then
            info_m("QNXSIM NOTE TEST_NODE saw no frame for frame number " & integer'image(n));
            return;
        end if;
        got := SW_CAN_Frame_type_rst_val;
        ctu_read_frame(got, TEST_NODE, chn);
        -- A remote frame: the word count as the core stored it is taken over and
        -- printed. It is the subject of check C5_RTR_RWCNT, not of this compare.
        if (expected.rtr = '1') then
            info_m("QNXSIM NOTE remote frame stored with RWCNT " & integer'image(got.rwcnt));
            expected.rwcnt := got.rwcnt;
        end if;
        compare_can_frames(expected, got, false, same);
        if (same) then
            ok := 1;
        end if;
    end procedure;

    ---------------------------------------------------------------------------
    -- Serve one scenario.
    ---------------------------------------------------------------------------
    procedure run_scenario(
        constant scen       : in    integer;
        signal   chn        : inout t_com_channel
    ) is
        variable btr        : std_logic_vector(31 downto 0) := (OTHERS => '0');
        variable btr_fd     : std_logic_vector(31 downto 0) := (OTHERS => '0');
        variable r          : std_logic_vector(31 downto 0) := (OTHERS => '0');
        variable kind       : integer;
        variable code       : integer;
        variable a          : integer;
        variable b          : integer;
        variable rc         : integer;
        variable ok         : integer;
        variable sent       : boolean;
        variable all_sent   : boolean;
        variable mode       : t_ctu_mode;
        variable frame      : t_ctu_frame;
        variable ctrs       : t_ctu_err_ctrs;
        variable bad        : integer := 0;
    begin
        -----------------------------------------------------------------------
        -- @1. Read BTR and BTR_FD of the DUT.
        -----------------------------------------------------------------------
        info_m("QNXSIM step 1: read the bit timing set by the test bench");
        ctu_read(btr, BTR_ADR, DUT_NODE, chn);
        ctu_read(btr_fd, BTR_FD_ADR, DUT_NODE, chn);

        -----------------------------------------------------------------------
        -- @2. Start the scenario in bridge.so.
        -----------------------------------------------------------------------
        info_m("QNXSIM step 2: start scenario " & integer'image(scen));
        rc := qnx_begin(scen, to_integer(signed(btr)), to_integer(signed(btr_fd)));
        check_m(rc = 0, "qnx_begin failed with " & integer'image(rc));

        -----------------------------------------------------------------------
        -- @3. Serve the requests until the scenario ends.
        -----------------------------------------------------------------------
        info_m("QNXSIM step 3: serve requests");
        loop
            kind := qnx_next(WORKER_TIMEOUT_S);
            if (kind = QN_RD) then
                a := qnx_arg(0);
                ctu_read(r, std_logic_vector(to_unsigned(a, 12)), DUT_NODE, chn);
                rc := qnx_reply(to_integer(signed(r)));
            elsif (kind = QN_WR) then
                a := qnx_arg(0);
                b := qnx_arg(1);
                ctu_write(std_logic_vector(to_signed(b, 32)),
                          std_logic_vector(to_unsigned(a, 12)), DUT_NODE, chn);
                rc := qnx_reply(0);
            elsif (kind = QN_SYNC) then
                code := qnx_arg(0);
                a    := qnx_arg(1);
                b    := qnx_arg(2);
                ok   := 1;
                if (code = SY_RX_AT_TEST) then
                    -- b is a factor of the poll budget; 0 or 1 leaves it unchanged
                    if (b > 1) then
                        rx_at_test(a, b, chn, ok);
                    else
                        rx_at_test(a, 1, chn, ok);
                    end if;
                elsif (code = SY_SEND) then
                    all_sent := true;
                    build_frame(a, frame);
                    for i in 1 to b loop
                        ctu_send_frame(frame, 1, TEST_NODE, chn, sent);
                        if (not sent) then
                            all_sent := false;
                            exit;
                        end if;
                        ctu_wait_frame_sent(TEST_NODE, chn);
                    end loop;
                    if (not all_sent) then
                        ok := 0;
                    end if;
                elsif (code = SY_NOACK) then
                    ctu_get_mode(mode, TEST_NODE, chn);
                    mode.acknowledge_forbidden := (a = 1);
                    ctu_set_mode(mode, TEST_NODE, chn);
                elsif (code = SY_SET_TEC) then
                    ctu_get_mode(mode, DUT_NODE, chn);
                    mode.test := true;
                    ctu_set_mode(mode, DUT_NODE, chn);
                    ctrs := (rx_counter => 0, tx_counter => a, err_norm => 0, err_fd => 0);
                    ctu_set_err_ctrs(ctrs, DUT_NODE, chn);
                elsif (code = SY_RELEASE_TSTM) then
                    ctu_get_mode(mode, DUT_NODE, chn);
                    mode.test := false;
                    ctu_set_mode(mode, DUT_NODE, chn);
                elsif (code = SY_WAIT_SP) then
                    for i in 1 to a loop
                        ctu_wait_sample_point(DUT_NODE, chn);
                    end loop;
                elsif (code = SY_SET_BT) then
                    -- a = BTR word, b = BTR_FD word, for TEST_NODE (A15 to A20)
                    ctu_turn(false, TEST_NODE, chn);
                    ctu_write(std_logic_vector(to_signed(a, 32)), BTR_ADR, TEST_NODE, chn);
                    ctu_write(std_logic_vector(to_signed(b, 32)), BTR_FD_ADR, TEST_NODE, chn);
                    ctu_read(r, BTR_ADR, TEST_NODE, chn);
                    if (r /= std_logic_vector(to_signed(a, 32))) then
                        info_m("QNXSIM PROBLEM BTR of TEST_NODE reads back " &
                               integer'image(to_integer(signed(r))) & ", wanted " & integer'image(a));
                        bad := bad + 1;
                        ok := 0;
                    end if;
                    ctu_read(r, BTR_FD_ADR, TEST_NODE, chn);
                    if (r /= std_logic_vector(to_signed(b, 32))) then
                        info_m("QNXSIM PROBLEM BTR_FD of TEST_NODE reads back " &
                               integer'image(to_integer(signed(r))) & ", wanted " & integer'image(b));
                        bad := bad + 1;
                        ok := 0;
                    end if;
                    ctu_turn(true, TEST_NODE, chn);
                    ctu_wait_err_active(TEST_NODE, chn);
                else
                    -- Not error_m: VUnit stops the simulation at the first error
                    -- (tb_report_pkg_vunit.vhd:185 to 209) and the rows that
                    -- follow would never print. The one check_m at the end
                    -- reports it.
                    info_m("QNXSIM PROBLEM unknown request code " & integer'image(code));
                    bad := bad + 1;
                    ok := 0;
                end if;
                rc := qnx_reply(ok);
            elsif (kind = QN_DONE) then
                exit;
            else
                info_m("QNXSIM PROBLEM the driver thread gave no request within the time limit");
                bad := bad + 1;
                exit;
            end if;
        end loop;

        -----------------------------------------------------------------------
        -- @4. The number of checks that differ. This is the only check_m (and
        -- the only stop of the run) after the loop. Every QNXSIM CHECK row and
        -- the QNXSIM END line have been printed by bridge.c before it, so one
        -- difference does not hide the rows after it. VUnit stops the run at
        -- the first failed check_m or error_m (tb_report_pkg_vunit.vhd:185 to
        -- 209); the pass line of VUnit exists only when this check holds.
        -----------------------------------------------------------------------
        info_m("QNXSIM step 4: checks that differ: " & integer'image(qnx_failures) &
               ", problems: " & integer'image(bad));
        check_m((qnx_failures = 0) and (bad = 0),
                "checks that differ from the driver expectation: " &
                integer'image(qnx_failures) & ", problems: " & integer'image(bad));
    end procedure;

    procedure qnx_seq_s1_ftest_exec(signal chn : inout t_com_channel) is
    begin
        run_scenario(1, chn);
    end procedure;

    procedure qnx_seq_s2_ftest_exec(signal chn : inout t_com_channel) is
    begin
        run_scenario(2, chn);
    end procedure;

    procedure qnx_seq_s3_ftest_exec(signal chn : inout t_com_channel) is
    begin
        run_scenario(3, chn);
    end procedure;

    procedure qnx_seq_s4_ftest_exec(signal chn : inout t_com_channel) is
    begin
        run_scenario(4, chn);
    end procedure;

    procedure qnx_seq_s5_ftest_exec(signal chn : inout t_com_channel) is
    begin
        run_scenario(5, chn);
    end procedure;

    procedure qnx_seq_s6_ftest_exec(signal chn : inout t_com_channel) is
    begin
        run_scenario(6, chn);
    end procedure;

    procedure qnx_seq_s7_ftest_exec(signal chn : inout t_com_channel) is
    begin
        run_scenario(7, chn);
    end procedure;

    procedure qnx_seq_s8_ftest_exec(signal chn : inout t_com_channel) is
    begin
        run_scenario(8, chn);
    end procedure;

end package body;

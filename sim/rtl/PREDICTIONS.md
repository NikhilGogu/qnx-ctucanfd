# Predictions for the RTL simulation (written before any run)

Source: results/sim-s0/TABLE.md (documents only) and sim/rtl/checks.def. This file is printed by
`selftest -p` from the same table that the bridge checks against, so the two cannot differ.
Nothing here was simulated. The RTL is the CTU CAN FD core at tag v2.7 (commit
b76a8888ecd10d2a1f38590eadfc8a3dc2394b48), target tb_rtl_medium_asic_max_feature.

How to read a row: the check passes when (RTL value and mask) equals the driver expectation.
The QEMU 6.2 column is from docs/DESIGN.md section 1. "Fake core" is 1 when the host selftest
must agree with the row. A mismatch of the RTL against the driver is recorded as it is;
the driver is not changed.

Flags as in TABLE.md: DIS = datasheet and driver (or datasheet and itself) disagree. NOTEST = no
CTU test found by name. CFG = depends on the core build. INFO = printed, not judged.

| # | Scenario | Check | Table rows | What is checked | Datasheet | CTU test | Prediction for the RTL | Driver expects | QEMU 6.2 | Fake core | Flag |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | 1 identify and reset | C1_IDENT | 1, 5 | identify returns EOK (DEVICE_ID[15:0] is 0xCAFD) | 3.1.1 | device_id | 0xCAFD, identify returns 0 | 0x0 (mask 0xffffffff) | yes | 1 |  |
| 2 | 1 identify and reset | C1_VERSION | 2 | version word (major in bits 15 to 8, minor in bits 7 to 0) | 3.1.2 | not found by name | the core release, not checked | printed only | unknown | 1 | NOTEST INFO |
| 3 | 1 identify and reset | C1_RESET_RC | 3 | ctucan_hw_reset returns EOK | 3.1.3, 2.2 | mode_rst | RST clears itself, reset poll ends | 0x0 (mask 0xffffffff) | yes | 1 |  |
| 4 | 1 identify and reset | C1_YOLO | 4 | probe read of YOLO_REG | 3.1.50 | not found by name | 0xDEADBEEF | 0xdeadbeef (mask 0xffffffff) | yes | 1 | NOTEST |
| 5 | 1 identify and reset | C1_MODE_CLR | 6 | MODE word after reset: RST and SETTINGS.ENA | 3.1.3, 3.1.4, 2.2 | mode_rst | both 0 | 0x0 (mask 0x400001) | yes | 1 |  |
| 6 | 1 identify and reset | C1_MODE_BUILD | 6 | MODE word after reset: FDE, RXBAM, TBFBO | 3.1.3, 3.1.4 | mode_rst | all three 1 | 0x2000210 (mask 0x2000210) | partly: word 0x10, no RXBAM, no TBFBO | 0 |  |
| 7 | 2 start with the test bench bit timing | C2_INT_MASK | 8, 9 | probe read of INT_MASK_SET after start | 3.1.10, 3.1.11 | int_txbhci, int_* | 0x3A3 (masked: 0xFFF without the used sources) | 0x3a3 (mask 0xfff) | yes | 0 |  |
| 8 | 2 start with the test bench bit timing | C2_BTR | 11 | BTR reads back what the driver wrote | 3.1.12, 2.8.1 | btr | the test bench nominal timing word | the word the driver wrote | no: reads 0 | 1 |  |
| 9 | 2 start with the test bench bit timing | C2_BTRFD | 12 | BTR_FD reads back what the driver wrote | 3.1.13, 2.8.1 | btr_fd | the test bench data timing word | the word the driver wrote | no: reads 0 | 1 |  |
| 10 | 2 start with the test bench bit timing | C2_BT_ROUND | 11, 12 | ctucan_bt_reg(decode(BTR)) and (BTR_FD) give the same words | 3.1.12, 3.1.13 | btr, btr_fd | 1 when both words survive the round trip | 0x1 (mask 0xffffffff) | not applicable | 1 |  |
| 11 | 2 start with the test bench bit timing | C2_RX_EMPTY | 13 | RX_STATUS.RXFRC after start | 3.1.6, 2.10.6 | command_rrb, command_frcrst | 0 | 0x0 (mask 0x7ff0) | unknown for counters | 1 |  |
| 12 | 2 start with the test bench bit timing | C2_MODE | 14, 15, 16 | MODE word after start: FDE, RXBAM, TBFBO, ENA | 3.1.3, 3.1.4, 2.6 | mode_fd_enable, mode_rxbam, settings_tbfbo, bus_start | all four 1 | 0x2400210 (mask 0x2400210) | partly: word 0x10 style, no RXBAM, no TBFBO | 1 | DIS(B) |
| 13 | 2 start with the test bench bit timing | C2_PRIO | 18 | TX_PRIORITY after ctucan_hw_tx_prio(4, 0) | 3.1.40, 2.9.1 | tx_priority, tx_priority_change | 0x4567: buffer 1 first | 0x4567 (mask 0x7777) | yes (priority 0 is never sent) | 1 |  |
| 14 | 2 start with the test bench bit timing | C2_FS_INTEG | 19 | FAULT_STATE right after ENA: error active not yet set | 3.1.16, 2.6 step 4 | fault_state, pc_fsm_transitions_integ | ERA 0 while the core integrates | 0x0 (mask 0x10000) | no: reads 0 (ERA never set) | 1 |  |
| 15 | 2 start with the test bench bit timing | C2_FS_ERA | 19 | FAULT_STATE after integration: error active | 3.1.16, 2.6 step 4 | fault_state, pc_fsm_transitions_integ | ERA 1 | 0x10000 (mask 0x10000) | no: reads 0 | 0 |  |
| 16 | 2 start with the test bench bit timing | C2_FCSI | 16 | INT_STAT.FCSI after integration | 3.1.7, 2.12 | int_fcs, bus_start | FCSI 1 | 0x10 (mask 0x10) | no: no fault confinement | 0 |  |
| 17 | 2 start with the test bench bit timing | C2_EWL | 20 | STATUS.EWL after start | 3.1.5 | status_ewl | 0 | 0x0 (mask 0x40) | yes (STATUS 0x84) | 1 |  |
| 18 | 2 start with the test bench bit timing | C2_INT_ENA_CLR | 61 | INT_ENA read after INT_ENA_CLR of the used sources | 3.1.9, 3.1.8 | int_* | 0 for those bits | 0x0 (mask 0xc5c) | yes | 1 |  |
| 19 | 2 start with the test bench bit timing | C2_INT_ENA_SET | 62 | INT_ENA read after INT_ENA_SET of the used sources | 3.1.8 | int_* | 0xC5C | 0xc5c (mask 0xc5c) | yes | 1 |  |
| 20 | 3 send | C3_TXST0 | 22 | TX_STATUS after reset: four empty buffers | 3.1.37, 2.9 | tx_status, txt_buffer_transitions | 0x8888 | 0x8888 (mask 0xffff) | yes (0x8888) | 1 |  |
| 21 | 3 send | C3_BOF | 21 | FAULT_STATE.BOF before the first frame | 3.1.16, 2.9.6 | fault_state | 0 | 0x0 (mask 0x40000) | yes in effect: reads 0 | 1 |  |
| 22 | 3 send | C3_F0 | 23, 24, 25, 26 | classic frame, 8 bytes, standard id, seen bit exact at TEST_NODE | 4.1.1 to 4.1.20 | dlc_can20_8_64_bytes | 1 | 0x1 (mask 0xffffffff) | yes | 0 | NOTEST (id, timestamp words) |
| 23 | 3 send | C3_F1 | 23, 24, 25, 26 | classic frame, extended id, seen bit exact at TEST_NODE | 4.1.1 to 4.1.20 | dlc_can20_8_64_bytes, mode_fd_enable | 1 | 0x1 (mask 0xffffffff) | yes | 0 | NOTEST (id, timestamp words) |
| 24 | 3 send | C3_F2 | 23 | remote frame, DLC 4, seen bit exact at TEST_NODE | 4.1.1 | dlc_can20_8_64_bytes | 1 | 0x1 (mask 0xffffffff) | yes | 0 |  |
| 25 | 3 send | C3_F3 | 23, 26 | CAN FD frame, 64 bytes, BRS, seen bit exact at TEST_NODE | 4.1.1 to 4.1.20 | dlc_can20_8_64_bytes, mode_fd_enable | 1 | 0x1 (mask 0xffffffff) | yes | 0 |  |
| 26 | 3 send | C3_RDY | 27 | TX_STATUS of buffer 0 right after TX_COMMAND set ready | 3.1.38, 2.9 | tx_cmd_set_ready | Ready, or TX in progress | 0x1 or 0x2 (mask 0xf) | no: Ready to TX OK inside the write | 1 |  |
| 27 | 3 send | C3_TXBHCI | 28 | INT_STAT.TXBHCI after the frame | 3.1.7, 2.12.3 | int_txbhci | 1 | 0x800 (mask 0x800) | yes | 0 |  |
| 28 | 3 send | C3_TXBHCI_CLR | 29 | INT_STAT.TXBHCI after the driver writes 1 to it | 3.1.7 | int_txbhci | 0 | 0x0 (mask 0x800) | yes | 0 |  |
| 29 | 3 send | C3_TOK | 30 | number of the four sent frames whose buffer read TX OK | 3.1.37 | tx_status | 4 | 0x4 (mask 0xffffffff) | yes | 0 |  |
| 30 | 3 send | C3_TXCE | 31 | number of the four buffers that read empty after set empty | 3.1.38 | tx_cmd_set_empty | 4 | 0x4 (mask 0xffffffff) | yes | 1 |  |
| 31 | 4 four buffers at once | C4_ALLRDY | 33 | buffers not empty right after one TX_COMMAND with mask 0xF | 3.1.38 | not found by name | 4 | 0x4 (mask 0xffffffff) | yes | 1 | NOTEST |
| 32 | 4 four buffers at once | C4_ORDER0 | 32 | frames at TEST_NODE in FIFO order, oldest = 0 (count in order) | 3.1.40, 2.9.1 | tx_priority, tx_priority_change | 4 | 0x4 (mask 0xffffffff) | yes | 0 |  |
| 33 | 4 four buffers at once | C4_ORDER2 | 32 | frames at TEST_NODE in FIFO order, oldest = 2 (count in order) | 3.1.40, 2.9.1 | tx_priority, tx_priority_change | 4 | 0x4 (mask 0xffffffff) | yes | 0 |  |
| 34 | 4 four buffers at once | C4_ALLTOK | 34 | number of buffers that read TX OK, summed over both rounds (4 in each) | 3.1.37 | tx_priority | 8 | 0x8 (mask 0xffffffff) | yes | 0 |  |
| 35 | 4 four buffers at once | C4_TXTCNT | 35 | TXTB_INFO.TXT_BUFFER_COUNT of this build | 1.7, 3.1.39 | not applicable | 4 for the medium target | 0x40000 (mask 0xf0000) | yes (QEMU has 4) | 0 | CFG |
| 36 | 5 receive | C5_ERFM | 41 | MODE.ERFM after reset | 3.1.3, 2.10.2 | mode_erfm | 0 | 0x0 (mask 0x1000) | yes (no error frames) | 1 | DIS(B) |
| 37 | 5 receive | C5_FFW_BITS | 40 | BRS and ESI bits of the first word of a classic frame | 4.1.1 | not found by name | 0 (not stated by the datasheet) | 0x0 (mask 0x600) | unknown | 1 | DIS(E) NOTEST |
| 38 | 5 receive | C5_RTR_RWCNT | 39 | RWCNT of a received remote frame | 4.1.1 | not found by name | 3 | 0x1800 (mask 0xf800) | no: QEMU stores the DLC words | 0 | NOTEST |
| 39 | 5 receive | C5_FLUSH | 43 | RXFRC after ctucan_hw_rx_flush | 2.10.6, 3.1.6 | command_rrb | 0 | 0x0 (mask 0x7ff0) | yes | 1 |  |
| 40 | 5 receive | C5_COUNT | 36 | frames that gave RXFRC = 1 (of four) | 3.1.34, 2.10.1 | rx_status_rxfrc | 4 | 0x4 (mask 0xffffffff) | yes | 1 |  |
| 41 | 5 receive | C5_SIZE | 37 | RX_MEM_INFO.RX_BUFF_SIZE of this build | 3.1.32 | rx_status | 128 words for the medium target | 0x80 (mask 0x1fff) | yes (0x800 words) | 0 | CFG |
| 42 | 5 receive | C5_RX0 | 38, 42 | ctucan_hw_rx returns EOK and the classic standard frame is identical | 4.1.1, 3.1.36 | rx_buf_consistency | 1 | 0x1 (mask 0xffffffff) | yes | 1 |  |
| 43 | 5 receive | C5_RX1 | 38, 42 | ctucan_hw_rx returns EOK and the classic extended frame is identical | 4.1.1, 3.1.36 | rx_buf_consistency | 1 | 0x1 (mask 0xffffffff) | yes | 1 |  |
| 44 | 5 receive | C5_RX2 | 38, 39 | ctucan_hw_rx returns EOK and the remote frame is identical | 4.1.1 | not found by name | 1 | 0x1 (mask 0xffffffff) | yes (driver takes both RWCNT values) | 1 | NOTEST |
| 45 | 5 receive | C5_RX3 | 38, 42 | ctucan_hw_rx returns EOK and the CAN FD frame with BRS is identical | 4.1.1, 3.1.36 | rx_buf_consistency, btr_fd | 1 | 0x1 (mask 0xffffffff) | yes | 1 |  |
| 46 | 5 receive | C5_RBNEI | 44 | INT_STAT.RBNEI with two frames in the FIFO | 3.1.7, 2.12.3 | int_rxne | 1 | 0x400 (mask 0x400) | unknown | 0 |  |
| 47 | 5 receive | C5_RBNEI_AGAIN | 44 | INT_STAT.RBNEI after write 1 and one frame read, one left | 3.1.7, 2.12.3 | int_rxne | 1 (set again, frames remain) | 0x400 (mask 0x400) | unknown | 0 |  |
| 48 | 6 overrun | C6_DOI | 45 | INT_STAT.DOI after the FIFO is overfilled | 3.1.7, 2.10.5 | int_do | 1 | 0x8 (mask 0x8) | yes (QEMU overflows) | 0 |  |
| 49 | 6 overrun | C6_DOR | 45 | STATUS.DOR after the FIFO is overfilled | 3.1.5, 2.10.5 | int_do | 1 | 0x2 (mask 0x2) | yes | 0 |  |
| 50 | 6 overrun | C6_CDO | 46 | STATUS.DOR after COMMAND.CDO | 3.1.6, 2.10.5 | command_cdo | 0 | 0x0 (mask 0x2) | yes | 1 |  |
| 51 | 6 overrun | C6_DOI_CLR | 47 | INT_STAT.DOI after write 1 to DOI | 3.1.7 | int_do | 0 | 0x0 (mask 0x8) | yes | 1 |  |
| 52 | 7 errors, bus-off, recovery | C7_ERR_TYPE | 49 | ERR_CAPT.ERR_TYPE after a frame nobody acknowledged | 3.1.41, 2.16.1 | err_capt_ack_ack | 3 (ACK error) | 0x60 (mask 0xe0) | no: reads 0 | 0 | DIS(A) comment only |
| 53 | 7 errors, bus-off, recovery | C7_BEI | 48 | INT_STAT.BEI after the ACK error | 3.1.7, 2.12.2 | int_be | 1 | 0x40 (mask 0x40) | no: no errors | 0 |  |
| 54 | 7 errors, bus-off, recovery | C7_TEC | 51 | REC_TEC.TEC after three tries without ACK (RTRTH = 2) | 3.1.17, 3.1.18 | retr_limit, fault_state | 24 (3 tries x 8) | 0x180000 (mask 0x1ff0000) | no: reads 0 | 0 |  |
| 55 | 7 errors, bus-off, recovery | C7_RETR | 56 | TXT state of the buffer after the retransmission limit | 2.9.4, 3.1.4 | retr_limit, retr_limit_2, retr_limit_3, one_shot | TX failed (6) | 0x6 (mask 0xf) | no: no errors | 0 |  |
| 56 | 7 errors, bus-off, recovery | C7_ABORT | 54 | TXT state of a Ready buffer after the abort command | 2.9.5, 3.1.38 | tx_cmd_set_abort | Aborted (7) | 0x7 (mask 0xf) | unknown: buffers never stay Ready | 0 |  |
| 57 | 7 errors, bus-off, recovery | C7_ERP | 52 | FAULT_STATE.ERP with TEC above 127 | 3.1.16, 2.11 | fault_state | 1 | 0x20000 (mask 0x20000) | no: reads 0 | 0 |  |
| 58 | 7 errors, bus-off, recovery | C7_BOF | 52 | FAULT_STATE.BOF with TEC above 255 | 3.1.16, 2.11 | fault_state, int_fcs | 1 | 0x40000 (mask 0x40000) | no: reads 0 | 0 |  |
| 59 | 7 errors, bus-off, recovery | C7_FCSI | 48 | INT_STAT.FCSI after the state changes | 3.1.7, 2.12.4 | int_fcs | 1 | 0x10 (mask 0x10) | no | 0 |  |
| 60 | 7 errors, bus-off, recovery | C7_EWL | 50 | STATUS.EWL with TEC above the warning limit | 3.1.5 | status_ewl | 1 | 0x40 (mask 0x40) | no | 0 |  |
| 61 | 7 errors, bus-off, recovery | C7_TBFBO | 53 | Ready buffers that read TX failed at bus-off (two were Ready) | 2.9.6, 3.1.4 | settings_tbfbo | 2 | 0x2 (mask 0xffffffff) | no: no bus-off | 0 |  |
| 62 | 7 errors, bus-off, recovery | C7_ERCRST | 55 | FAULT_STATE.ERA after COMMAND.ERCRST and the recovery bits | 3.1.6, 2.5 note | command_ercrst | 1 | 0x10000 (mask 0x10000) | no: no bus-off | 0 | DIS(C) |
| 63 | 7 errors, bus-off, recovery | C7_BOF_GONE | 55 | FAULT_STATE.BOF after the recovery bits | 3.1.16 | command_ercrst | 0 | 0x0 (mask 0x40000) | yes in effect: reads 0 | 0 |  |
| 64 | 7 errors, bus-off, recovery | C7_ERRNORM | 63 | ERR_NORM_FD register, read for the log | 3.1.19, 3.1.20 | err_norm_fd | counters, not checked | printed only | unknown | 1 | INFO |
| 65 | 8 stop | C8_PRE_TOK | 58 | before stop: the buffer that was sent reads TX OK | 2.5, 2.7 | disable_in_tx | TX OK (4) | 0x4 (mask 0xf) | yes | 0 |  |
| 66 | 8 stop | C8_PRE_RX | 60 | before stop: one received frame is in the RX FIFO | 2.10 | command_rrb | 1 | 0x10 (mask 0x7ff0) | yes | 1 |  |
| 67 | 8 stop | C8_ENA_CLR | 57 | INT_ENA after ctucan_hw_stop | 3.1.9 | int_* | 0 | 0x0 (mask 0xfff) | yes | 1 |  |
| 68 | 8 stop | C8_ENA | 58 | SETTINGS.ENA after ctucan_hw_stop | 2.5, 2.7, 3.1.4 | disable_in_tx | 0 | 0x0 (mask 0x400000) | yes | 1 |  |
| 69 | 8 stop | C8_TXT_ETY | 58 | TX_STATUS after stop: all four buffers empty | 2.5, 2.7 | disable_in_tx | 0x8888 | 0x8888 (mask 0xffff) | no: QEMU keeps the buffers | 0 |  |
| 70 | 8 stop | C8_INTSTAT | 59 | INT_STAT after ctucan_hw_stop (a frame is still in the FIFO unless ENA 0 flushes it) | 3.1.7 | int_* | 0 | 0x0 (mask 0xfff) | yes | 0 |  |
| 71 | 8 stop | C8_RX_FLUSH | 60 | RX_STATUS.RXFRC after stop | 2.5, 2.10.6 | command_rrb | 0 (ENA 0 flushes the FIFO) | 0x0 (mask 0x7ff0) | unknown | 0 |  |
| 72 | 8 stop | C8_RECTEC | 58 | REC_TEC after stop | 2.5, 2.7 | disable_in_tx | 0 | 0x0 (mask 0xffffffff) | no: reads 0 | 1 |  |

Checks: 72.

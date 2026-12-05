# ctucanfd: design

`dev-can-ctucanfd` v0.3.0 is a native QNX 8.0 CAN driver, built on the CAN DDK (`libcan.a`), for the CTU CAN FD IP core on PCI. QEMU emulates that board as `ctucan_pci`, so CAN and CAN FD software for QNX can run in QEMU with no CAN board and talk to host tools over SocketCAN. The only other QEMU CAN path for QNX that we found, dev-can-linux, runs Linux SJA1000 drivers (kvaser_pci), which cannot carry CAN FD.

Measurements ran on one Linux host (Ubuntu 22.04, QEMU 6.2.0) against a QNX 8.0 x86_64 target built with mkqnximage.

## 1. The hardware as QEMU 6.2 models it

QEMU side (`qemu-system-x86_64 -device ctucan_pci,help`): two link properties, `canbus0` and `canbus1`, one per core. The board refuses to realise unless both are set. The bus object id must not be the bare string `canbus0`: QEMU then fails with `Path 'canbus0' does not uniquely identify an object`, so the scripts use `canbus0-bus`.

`info pci` in the QEMU monitor:

```
Class 3081: PCI device 1760:ff00   (class 0x0c09, CAN bus controller)
IRQ 10, pin A
BAR0: 32 bit memory at 0xfeba0000 [0xfeba7fff]
BAR1: 32 bit memory at 0xfeb90000 [0xfeb9ffff]
```

QNX side, `pci-tool -vvv -d 0:5:0`: `vid/did: 1760/ff00`, `class/subclass/reg: 0c/09/00 CANbus Serial Bus Controller`, `cmd/status registers: 103/0`, two 32-bit MEM address spaces, both `ENABLED`.

`probe/ctucan_probe.c` attaches through the PCI server, maps both BARs and reads:

```
irq: 10 (of 1)
BAR0+0x0000 bridge id: 0xc0000002 (cores=2)
core0 DEVICE_ID=0xcafd VERSION=2.2 (raw 0x0202cafd) OK
core0 MODE=0x00000010 STATUS=0x00000084 RX_MEM_INFO=0x08000800 TX_STATUS=0x00008888 YOLO=0xdeadbeef
core1 DEVICE_ID=0xcafd VERSION=2.2 (raw 0x0202cafd) OK
```

BAR0 holds the bridge id (core count in bits 3:0) and BAR1 holds the cores, one every 0x4000 bytes, with their identification registers. After reset each core reports FDE set (MODE 0x10), idle with TX buffers free (STATUS 0x84), an 8 KiB RX FIFO that is empty (0x800 words, 0x800 free) and four empty TXT buffers (0x8888).

What the QEMU 6.2 model leaves out or does differently (from reading `hw/net/can/ctucan_core.c` and `ctucan_pci.c`, confirmed where a register read could show it):

| Behaviour | Consequence for the driver |
|---|---|
| No bit timing: BTR and BTR_FD read back `0x00000000` after the driver wrote them | Timing is computed and written for silicon; QEMU ignores it |
| No error counters, fault confinement, bus errors or bus-off | Error paths cannot be exercised in QEMU (section 8) |
| A TXT buffer goes ready to TX OK inside the TX_COMMAND write | TX completion interrupt is pending before the write returns |
| A ready buffer with priority 0 is never sent (fixed in QEMU master by commit d639f909, not yet in a QEMU release); all ready buffers are sent inside one TX_COMMAND write, highest priority first | Rotating priorities 7 down to 4 (section 5) |
| Interrupt output is INT_STAT AND INT_ENA; INT_MASK only stops new bits latching (also datasheet 2.12) | The output is switched off with INT_ENA_CLR (section 3) |
| A remote frame from the host is stored with DLC worth of data words (silicon stores none) | RX accepts both word counts for RTR frames |
| Disabling the core (SETTINGS.ENA = 0) leaves the TXT buffers as they are; silicon empties them | Restart quiesces TX first, then resets the core |
| EWL_ERP_FAULT, REC_TEC and ERR_CAPT read 0 | FAULT_STATE reads "none of active, passive, bus-off"; the driver treats that as not bus-off |
| Writes narrower than 32 bits are not shifted into place | All register access is 32-bit, 16-bit fields go through their word |
| Both cores drive one `qemu_irq`; each core raises or lowers it alone | Use one core per board for interrupt-driven nodes; a second node gets a second board |
| No bus timing: frames from the host land in the FIFO as fast as the host sends | The FIFO has 0x800 words and a 64-byte frame takes 20, so unpaced bursts overflow it after 102 frames of 64 bytes |
| No acceptance filters: the filter registers are neither stored nor read back, `FILTER_STATUS` reads 0 | Software filtering only (section 4.1) |

## 2. Driver architecture on the CAN DDK

### 2.1 Model

The CAN DDK (QNX docs: `com.qnx.doc.ddk/topic/can/`) defines a driver as a standalone executable that statically links `libcan.a`. libcan creates one resource manager path per mailbox, `/dev/canU/rxN` and `/dev/canU/txN`, on a single-threaded dispatch loop. The driver supplies callbacks in `can_drvr_funcs_t`:

- `transmit(CANDEV *)`: libcan has queued a frame on a TX mailbox.
- `devctl(CANDEV *, io_devctl_t *)`: called first for every devctl. Return a byte count for data, `EOK`, or -1 with errno; errno `ENOTSUP` hands the command back to libcan's default handling (that is how `CAN_DEVCTL_WRITE_CANMSG_EXT` and `CAN_DEVCTL_READ_CANMSG_EXT` reach the queues).
- `event_handler(void *hdl, int code)`: called for the interrupt pulse. It returns the `CANDEV` that has news (libcan then replies to blocked readers or refills a TX mailbox) and is called again until it returns NULL.

Queues are libcan's: each `CANDEV` has a `free_queue` and a `msg_queue` of `canmsg_t`, moved with `canmsg_dequeue_element()` and `canmsg_queue_element()`; the DDK's `CANDEV` page says the driver may change only `cflags` and must manipulate the queues through those two functions. The resource manager "is single-threaded, and all callbacks are executed in the same thread" (DDK overview). The driver links for x86_64 with `-lcan -lpci -lsecpol -lslog2`.

Device numbering follows QNX's convention: RX mailboxes first, TX numbered after them. With the defaults that is `/dev/can1/rx0` and `/dev/can1/tx1` for core 0.

### 2.2 Source layout

| File | Role |
|---|---|
| `src/ctucanfd_regs.h` | Register map and bit fields, written from the datasheet |
| `src/ctucanfd_hw.[ch]` | One core: identify, reset with timeout, start/stop, TXT buffer write and commands, rotating priorities, validated RX pop, DLC tables, bit timing. No libcan or OS state |
| `src/ctucanfd_fi.c` | Fault injector for the hardware layer, only in `make FI=1` builds (section 8) |
| `src/ctucanfd_time.h` | Timestamp arithmetic: the 32-bit offset and the 64-bit value (section 4) |
| `src/ctucanfd_devctl.h` | Driver-specific devctls and pulse codes, shared with the tools |
| `src/ctucanfd_timer.[ch]` | The TX wait's one-shot timer and its helper process, which turns each expiry into `CTUCAN_DEVCTL_TIMER` (section 5) |
| `src/dev-can-ctucanfd.c` | Options, PCI attach, libcan glue, bounded interrupt service, TX ring, error policy, devctls, shutdown |
| `tools/canfd-test.c` | Client: send, write, recv, sequenced send/receive, stats, timing, recovery, fault injection and its ticker, devctl monitor, pulses, and `tester` for a second node (section 10b) |
| `tools/ecu-sim.c` | Simulated battery-management ECU with an echo service (sections 10a, 10b) |
| `tools/ctucan-supervisor.c` | Restarts the driver when it dies (section 9) |
| `probe/ctucan_probe.c` | Identification probe |
| `scripts/qemu-can.sh`, `host-vcan.sh`, `quickstart.sh` | QEMU launch with CAN, host vcan0, one-command setup up to the gate test |
| `scripts/gate-test.sh`, `test-suite.sh`, `tests/ctutest.py` | Quick check, full suite runner, end-to-end tests |
| `tests/host/` | Unit tests of the hardware layer, the driver, the fault-injection build and the supervisor on a fake core and a fake libcan, host compiler, no QNX (`docs/TESTS.md`) |
| `codelab/` | The codelab, its dry-run record and the scripts that ran it |

### 2.3 Startup

1. Options, then bit timing from the core clock (default 100 MHz): 500 kbit/s nominal at 87.5 % sample point (`brp 4 tq 50`) and 2 Mbit/s data at 75 % (`brp 1 tq 50`), SJW no larger than either phase segment.
2. `ThreadCtl(_NTO_TCTL_IO_LEVEL, _NTO_IO_LEVEL_1)`. Without I/O privileges the probe died with SIGSEGV during PCI access. The `ThreadCtl()` entry of the QNX 8.0 library reference describes level 1 as port I/O plus interrupt disable and enable for the calling thread, and recommends `_NTO_TCTL_IO_LEVEL` over the older `_NTO_TCTL_IO`. With it, `pci_device_attach()` and the BAR mappings work on tc (driver start log: `B0:D5:F0 BAR1 0xfeb90000 core 0 of 2, irq 10`).
3. `pci_device_find(idx, 0x1760, 0xff00)`, `pci_device_attach(..., pci_attachFlags_EXCLUSIVE_OWNER)`, `pci_device_read_ba()`, `pci_device_read_irq()` (gives 10). BAR0's bridge id gives the number of cores: `-c 2` is refused with `core 2 requested, bridge id 0xc0000002 reports 2 core(s)` (exit 19). The 16 KiB window of the chosen core in BAR1 is mapped with `PROT_NOCACHE`.
4. DEVICE_ID must read 0xCAFD; then a soft reset (MODE.RST) that must bring back the reset values within a bounded poll, or the driver exits. A restarted driver starts with the core in its reset state.
5. `can_resmgr_init()`, then `can_resmgr_init_device()` and `can_resmgr_create_device()` for every mailbox, each result checked; any failure unwinds what was set up (interrupts, devices, resource manager, mapping, PCI attach) in reverse order.
6. `can_resmgr_attach_intr()` for the interrupt, with pulse code 0; the driver attaches nothing else.
7. Start the core. The driver reads MODE and SETTINGS first and changes only the bits it owns: MODE.FDE and BMM, and SETTINGS.ILBP, NISOFD, ENA, and RTRLE and RTRTH with `-R`. It also sets MODE.RXBAM and SETTINGS.TBFBO to 1 in every write, on every core version. Both reset to 1 (datasheet 3.1.3 and 3.1.4), and the driver is written for that value: with RXBAM = 0 a read of RX_DATA does not advance the read pointer, and with TBFBO = 0 the TXT buffers do not fail at bus-off. So a core that other software left with one of them at 0 is put right at start. All other bits stay as the core has them. The new value is written while the core is off the bus, and a second write sets SETTINGS.ENA, so the core never joins the bus with a configuration it has not taken yet. RBNEI, DOI, TXBHCI, EWLI, FCSI and BEI (unless `-E`) are enabled and every other source is masked. Then the driver reads FAULT_STATE. After ENA the core is bus-off while it integrates into the bus, and a Set ready command in that time moves the TXT buffer to "Aborted" at once when SETTINGS.TBFBO = 1 (datasheet 2.9.7, note), which the driver sets. So if FAULT_STATE reads bus-off, the driver sets an integration hold: no Set ready is issued and frames stay queued in libcan. Any other reading sets nothing: QEMU 6.2 reads 0 (none of the three states, section 1), and error passive is no integration. The hold ends when an FCSI interrupt shows FAULT_STATE at error active, or when the next write, TX interrupt or FAULT_STATE change finds it there by reading FAULT_STATE once. The same happens after every restart (`SET_TIMING`). Then the driver sets the TXT priorities, points stdin, stdout and stderr at `/dev/null` and calls `can_resmgr_start()`. The driver leaves its parent once it runs (section 9); before stdio was released, `ssh target /tmp/dev-can-ctucanfd` printed the start lines and never returned, because the running driver held the session's output open. Everything after start-up goes to slog2.

The order of the two MODE writes was checked only as register values, by the host unit tests and by the final MODE word in a register dump under QEMU, and not as bus behaviour, because QEMU does not show when the core joins the bus.

## 3. Interrupts on QNX 8

The QNX 8.0 migration guide (`com.qnx.doc.qnxsdp.migration/topic/kernel.html`): "Interrupt Service Routines (ISRs) are no longer supported. Instead, QNX has a new mechanism for attaching threads to interrupts: Interrupt Service Threads (ISTs). If you are using events, there is currently no need for you to update your code". `InterruptAttach()` and `InterruptAttachArray()` are listed as removed; `InterruptAttachThread()` is new.

### 3.1 What runs where

The CAN DDK documents the interrupt contract: `can_resmgr_attach_intr()` "associates an IRQ and pulse code with the CAN pulse handler", which calls `event_handler()` when the interrupt occurs; "the interrupt doesn't fire again until it's unmasked"; once the interrupt is fully handled the handler "must call the InterruptUnmask() function and return NULL"; libcan calls `event_handler()` repeatedly until it returns NULL; for a returned TX device it calls `transmit()`, and for a returned RX device it "unblocks the client that was blocked the longest". All device work runs on libcan's resource-manager thread, which receives the interrupt as a pulse. `pidin irq` on tc shows the one attachment: IRQ 10 (`0xa`) delivering a pulse with code 0 to a connection of the driver's process. `pidin -p dev-can-ctucanfd` shows two threads: the resource manager thread (`10r RECEIVE`) and a thread at priority 254 in state `INTR`. That build created no thread, so that one comes with the interrupt attachment; `pidin -p dev-can-ctucanfd irqs` lists the attachment under it (`0xa`, `=PULSE`). The driver creates no thread of its own. It forks one helper process for the TX wait timer (section 5), so `pidin -p dev-can-ctucanfd` lists two processes, and `slay dev-can-ctucanfd` signals both (checked on QNX 8.0: plain `slay` with several matches signals all of them without asking). The helper keeps no driver state and reaches the driver only through a devctl, which libcan runs on its own thread like any other.

### 3.2 Bounded service in interrupt-driven batches

Each interrupt pulse does one bounded batch: at most 64 frames moved from the RX FIFO, at most 8 passes over INT_STAT, at most 64 RX mailbox returns to libcan, and the TXT buffers that have finished (four at most, judged from one TX_STATUS snapshot per pass, never cut short by the RX budget). The pulse ends with exactly one `InterruptUnmask(0, iid)`, checked (`unmask_err`). The driver uses one pulse code and sends no pulses itself.

Work that is left over stays visible to the core as a pending interrupt status bit. Frames left in the FIFO keep RBNEI set (the core sets it again while the FIFO is not empty). Reader notifications left over keep RBNEI set too: the driver acknowledges RBNEI only after the pulse's mailbox returns are done (`notify_deferred` counts the pulses that held it). TX completions that arrive during the batch set TXBHCI again. Before the unmask the driver turns the core's interrupt output off (INT_ENA_CLR; the output is INT_STAT AND INT_ENA, INT_MASK only stops bits latching, datasheet 2.12 and QEMU's `ctucan_update_irq()`) and reads INT_ENA back, because a PCI memory write is posted and only a read from the device waits for it; after the unmask it turns the output on again, so any pending bit raises the line afresh and the kernel delivers the next pulse. Between two pulses libcan's thread returns to its message loop. Whether a waiting client is served before the next pulse depends on the priorities of the pulse and of the client's message.

Results on tc (`docs/test-results.txt`). Target timings omitted. Run the example locally for full output.

- `burst_batches`: 300 host frames of 64 bytes in bursts of 90 (more than one batch): all 300 reached the reader in order, at least one pulse left work for the next one, `unmask_err` stayed 0, and a client issuing `CAN_DEVCTL_GET_STATS` back to back was answered while frames were still coming in. The pulse count, the largest batch and the number of answers differ from run to run, so they are not stated here. The longest devctl time is omitted.
- `fi_batches`: the same with the batch forced down to 4 frames: 90 of 90 frames in order, no pulse took more than 4 frames, `unmask_err` 0, and devctls were answered while frames were coming. The longest devctl time is omitted.
- `fi_reader_budget`: one mailbox return per pulse and readers blocked on four mailboxes: every reader finished, with 30 pulses holding RBNEI for readers. An earlier version of this test put all four readers on one mailbox: there was one interrupt pulse and one mailbox return, and all four readers got their 10 frames, so one return can wake several readers of a mailbox. The test therefore spreads the readers over four mailboxes, where each return wakes only that mailbox's readers.

libcan's thread takes pulses and client messages in priority order (MsgReceive), so a sustained stream of interrupts at a priority above the clients' can keep a client waiting for longer (section 11).

While the core is stopped (a restart whose reset failed, or shutdown) an interrupt pulse is unmasked as usual but the core's output is left off, so status left in the core cannot bring pulse after pulse (`stopped_pulses`). `fi_reset_storm`: a reset that never reaches the core, with RX frames left in the FIFO and a pulse queued behind the restart, gave 1 such pulse and then no pulse in the next second; the same test with this check removed from the driver saw 693 pulses.

A client that sends a pulse with the interrupt code would make the driver unmask an interrupt it did not mask; the kernel refuses when nothing is masked and the driver counts it (`spoofed_irq_pulse`). The driver cannot tell such a pulse from a real one; section 11.

### 3.3 Lost interrupt and the output toggle

The first version of the driver stalled under a 1 ms paced burst: the controller held a full FIFO and a pending, enabled interrupt that never fired (`INT_STAT 0x00000409`, `RX_STATUS 0x00000660`). An event that arrived between the last INT_STAT read and the unmask left the line asserted, and no new interrupt came for a line that was already high. That version re-read INT_STAT after unmasking and looped. The driver now disables the core's interrupt output before unmasking, reads INT_ENA back so that posted write has reached the core, and enables the output afterwards, so a pending event produces a fresh rising edge after the unmask. The read-back was checked only as register accesses, by the host unit tests with a fake core that holds writes until the next read, and not as behaviour on a bus or on silicon, because QEMU on x86 shows no posted-write race. `rearm_pending` counts the times an event was pending at that point.

### 3.4 Explicit IST (not in v0.1)

QNX recommends explicit interrupt threads (`InterruptAttachThread()`) "to increase efficiency and control". An explicit IST could drain the RX FIFO into a ring at a priority above client threads, so RX latency would not depend on how busy libcan's thread is. The driver has no explicit IST; the measurements so far show no dispatch contention.

## 4. RX path

The RX FIFO holds frames as a frame format word (DLC, RTR, IDE, FDF, BRS, ESI, RWCNT), an identifier word, two timestamp words and up to 16 data words. The driver checks the format word against itself before it reads anything else: RWCNT must be what the DLC and frame format need (3 plus the data words; for a remote frame 3, or 3 plus the data words as QEMU stores it), a remote frame must not be CAN FD, BRS and ESI only appear in CAN FD frames, and the frame must fit in what the FIFO holds (RX_MEM_INFO). On any mismatch nothing more is consumed and the whole FIFO is flushed (COMMAND.RRB), counted in `rx_flushes` and `rx_flushed`: where the next frame starts is unknown, and a payload word could pass for a format word. `fi_rx_corrupt` sends frames whose payload words are all valid-looking format words and corrupts one format word: with the frames back to back, 5 were delivered intact and 15 flushed; paced, 19 delivered and 1 flushed; nothing was fabricated in either case.

The identifier word uses the same layout as a libcan MID (11-bit id in bits 28:18, 29-bit id as is), so ids pass through unchanged and `ext.is_extended_mid` comes from IDE.

Each RX mailbox has a MID, a filter and an identifier format. A frame goes to every mailbox with filter 0, and to a mailbox with a non-zero filter when `((mid ^ mbox.mid) & mbox.mfilter) == 0` and the frame has the mailbox's format (11-bit by default, 29-bit with `-x`). When a mailbox queue is full the oldest frame is dropped (`sw_receive_q_full`). A FIFO overrun clears STATUS.DOR before DOI, as the datasheet requires, and is counted in `hw_receive_overflows`.

An RX mailbox is returned to libcan as long as it has both queued frames and blocked readers (the `msgcnt` and `cnt` fields of its queues in `<hw/libcan.h>`), up to 64 returns per pulse; a mailbox whose counts do not shrink after a return is left alone for that pulse. Returns left over are continued by the next interrupt pulse (section 3.2). A return that wakes nobody (neither count shrinks) keeps the notification pending, so RBNEI stays held, for up to 8 pulses in a row; after that the mailbox's queued frames are dropped, counted (`notify_stuck`, `rx_discarded`) and logged, and RBNEI is released. `fi_reader_nowake` makes every return wake nobody: 5 frames gave 5 such recoveries in 40 pulses, and once wake-ups worked again the same blocked reader got the next 3 frames. With four readers blocked on one mailbox, each of 200 host frames reached exactly one reader and all four finished (`readers` test).

### 4.1 Hardware acceptance filters (not used)

The core can have filters A, B and C (mask and value) and a range filter, programmed through FILTER_A_MASK to FILTER_RAN_HIGH and FILTER_CONTROL, active when MODE.ACF is set; FILTER_STATUS (SFA, SFB, SFC, SFR) says which were synthesised (datasheet 2.7.0, sections 2.10.9 and 3.1.31). QEMU 6.2 does not model them. Source reading of `hw/net/can/ctucan_core.c` at tag v6.2.0 (SHA-256 986550f1...): `ctucan_mem_write()` has cases only for MODE, COMMAND, INT_STAT, INT_ENA_SET/CLR, INT_MASK_SET/CLR, TX_COMMAND and TX_PRIORITY, so filter writes are dropped; `ctucan_mem_read()` has no filter case and returns 0; `ctucan_receive()` stores every frame while the core is enabled, with no MODE.ACF or filter check. The filter fields exist in the state struct only for migration (VMSTATE). On the target, `ctucan-probe` reads `FILTER_STATUS=0x0000 filters present: none` on both cores. The driver does not program the filters; filtering is in software, per mailbox, as above.

QEMU leaves the timestamp words at zero, so `ext.timestamp` is CLOCK_MONOTONIC in microseconds plus an offset, as 32 bits that wrap every 2^32 us. `CAN_DEVCTL_SET_TIMESTAMP` sets the offset so the timestamp reads the value asked for at that moment. The arithmetic is in `src/ctucanfd_time.h`, all unsigned, and `tests/host/test_time.c` checks it across the wrap. `CTUCAN_DEVCTL_GET_TIMESTAMP64` returns the same clock as 64 bits, which do not wrap and whose low 32 bits equal the 32-bit timestamp. The 32-bit timestamp wraps every 2^32 us, about 71.6 minutes; a reader that subtracts two timestamps as unsigned 32-bit values gets the right interval across one wrap, and one that needs longer intervals uses the 64-bit devctl. Inside the driver no interval is computed from the 32-bit value: deadlines, the TX wait, the slow-TX diagnostics and the register dump limit all use 64-bit CLOCK_MONOTONIC values (`now_ms()`, `mono_us()`). `test_driver` (`body_wrap`) starts the clock 2 ms before the wrap and checks a TX wait deadline across it, the unsigned difference of two 32-bit timestamps, and that the 64-bit timestamp keeps counting.

## 5. TX path

libcan queues a frame and calls `transmit()`. The driver takes frames round robin across TX mailboxes and keeps up to four in the core's TXT buffers (`-T 1..4`, default 4). A frame goes into the buffer at the head of a ring only if TX_STATUS shows that buffer writable (Empty, TX OK, TX failed, Aborted; datasheet 2.9). The driver copies what it needs (sequence, id, length, format) into its own slot for that buffer and returns libcan's queue element at once. All buffers filled in one pass are set ready with one TX_COMMAND.

Order: the core sends the ready buffer with the highest priority first. The oldest buffer in flight gets priority 7 and each later one one less; when the oldest finishes, the priorities rotate so the next oldest gets 7 (the scheme Linux's ctucanfd driver uses). QEMU 6.2 never sends a buffer with priority 0, so the priorities run 7 down to 4.

Completion: on TXBHCI the driver acknowledges it, takes one TX_STATUS snapshot and retires buffers strictly from the oldest, as many as have finished (four at most, independent of the RX budget, so no finished buffer is left behind once TXBHCI is cleared): TX OK counts as transmitted, TX failed as a frame error, Aborted as aborted, and Empty while a frame was in flight as lost (`tx_lost`). A later buffer that finishes while an older one is still pending counts as an ordering fault (`tx_order_err`); both decisions use the same snapshot. A plain `write()` has `mid == CAN_MSG_MID_UNKNOWN`; the mailbox then supplies the id and its format (11-bit, or 29-bit with `-x`), and the frame is a data frame whatever the reused queue element held before.

The TX wait: before a `CAN_DEVCTL_SET_TIMING` restart, at bus-off (section 8) and at shutdown (section 9), TX admission stops and the frames in TXT buffers get up to 20 ms to finish (phase FINISH); then the rest are aborted and get up to 20 ms again (phase ABORT); whatever is still not final then is given up and counted (`tx_abort_forced`). Aborted frames are dropped and counted (`tx_aborted`); frames still in libcan's queues are kept and sent after the wait. Bus-off starts directly in phase ABORT.

libcan's thread never sleeps for this wait. A forked helper process sends the TX wait timer pulse. The wait is a state in the driver (`txw`, the phase and its deadline), and each step (`txw_step()`) retires what has finished, moves to the next phase at a deadline, or ends the wait. A step runs after each interrupt pulse's service batch, at the start of every devctl, and on every `transmit()` call. A step also runs when the deadline passes with nothing else happening: libcan gives a driver no way to receive its own pulses, and a thread of the driver cannot open the driver's own device: libcan does not attach the paths with `_RESMGR_FLAG_SELF`, so the open fails with ENOENT (an earlier version of this driver used a helper thread; it did exactly that on QNX 8.0 in AWS run 2, and the abort bound was then kept only by the next interrupt or devctl). So `src/ctucanfd_timer.c` forks a helper process at the start of `main()`, while the driver has one thread and nothing attached or mapped, and arms a one-shot CLOCK_MONOTONIC timer (`TIMER_ABSTIME`) whose pulse goes to the helper's channel. The helper sends `CTUCAN_DEVCTL_TIMER` for each expiry to `/dev/canU/rx0`, and ends on `_PULSE_CODE_DISCONNECT` when the driver stops its timer or ends. The devctl does nothing but run the step. The resource-manager thread only arms and disarms the timer and never sends to the helper, so neither waits on the other. When the wait ends (`txw_done()`), what it was for runs on the same thread: the deferred restart, or with `-a` the bus-off recovery request.

`SET_TIMING` with no frame in a TXT buffer restarts at once, and the reply says whether the reset worked. With frames in flight the reply is EOK at once and the restart is deferred until the wait ends: bit 11 of the `GET_XSTATS` state (`restart_pending`) is set until then, and bit 10 (`tx_wait`) while any wait is on. A reset that fails in a deferred restart is counted in `restart_fail` and logged (`deferred restart failed, core left stopped`). A second `SET_TIMING` while a restart is pending replaces the timing that restart will use. `canfd-test timing` polls bit 11 after a deferred request and prints `restart deferred until the TXT buffers were done: No error`, or `Connection timed out` if the reset failed. A restart never runs inside a service batch. Before the reset, which empties the RX FIFO, the driver reads the frames in it out and queues them for the readers, once with the core on the bus and once after it has left the bus; a frame that arrives in between is not lost (`test_rx_restart`).

Slow TX diagnostics: a TXT buffer that takes more than 3 ms from being set ready to being retired is counted (driver-local `tx_slow`, shown by `DEBUG_INFO`) and logged at most once every 100 ms (`slow TX: frame ... us to retire ...`), with the interrupt pulses since it was set ready, the gap between the last two pulses, how long before the retire it was first seen final outside a pulse (`final seen`), and what was in flight and queued. It is there for `restart_under_load` (docs/TESTS.md).

Tests (`scripts/tests/ctutest.py`, numbers from `docs/test-results.txt`):

- `tx_order`: one writer with no pacing, 2000 frames: all 2000 reached vcan0 in order. In QEMU a TXT buffer completes inside the TX_COMMAND write, so the driver rarely has several frames ready at once (the test checks order and `tx_order_err` 0; how many buffers were in flight differs from run to run).
- `fi_tx_order`: the fault-injection build holds each completion until a 4 ms grid point at least 5 ms later and releases at most three per millisecond, oldest first, so the driver refills several buffers in one command at changing ring positions: 1000/1000 frames in order across 249 multi-buffer TX commands, max 4 in flight, `tx_order_err 0`. QEMU sent each frame when it was set ready, so this checks the order the driver sets buffers ready and the priorities QEMU applies to buffers ready together.
- `fi_tx_order_fixed`: the same run with the first version's fixed priorities (buffer n gets n + 1) as a negative control: 996 order breaks in 1000 frames.

## 6. CAN FD

The framework carries CAN FD: `CAN_MSG.dat[CAN_MSG_DATA_MAX]` with `CAN_MSG_DATA_MAX_CANFD 64`, and `CANDEV.cflags` bit 31 (`CANDEV_CFLAG_CANFD`). `CAN_MSG` has no per-frame FDF, BRS or ESI flags, so the frame format is a driver policy:

- CAN FD is on by default (`-C` for classic only). Frames longer than 8 bytes go out as CAN FD with BRS (`-S` turns BRS off; `-A` sends every frame as CAN FD).
- Lengths are rounded up to the next CAN FD size (12, 16, 20, 24, 32, 48, 64) and zero padded; the `tx_lengths` test checks every length from 0 to 64 on vcan0, payload and padding byte for byte.
- `CAN_DEVCTL_WRITE_CANMSG_EXT` is refused (EINVAL) above 64 bytes (8 in classic mode), and for a remote frame that would have to be CAN FD (more than 8 bytes, or `-A`), since CAN FD has no remote frames. Remote frames of up to 8 bytes go out as classic RTR frames.
- RX accepts classic and CAN FD frames alike. The API cannot report FDF, BRS or ESI to clients; carrying them in `CAN_MSG.rsv` would need QNX's agreement.
- The driver counts frames by format: RX from the format word (classic, FDF, BRS, ESI) and TX from the format it chose (classic, CAN FD, BRS). `CTUCAN_DEVCTL_GET_FDSTATS` returns the counts and `canfd-test fdstats` prints them. They are a separate devctl so the `CTUCAN_DEVCTL_GET_XSTATS` reply keeps its size. The TX policy is one function, `ctucan_tx_flags()`, which `tests/host/test_frames.c` checks for every option and length. The `fd_flag_counts` test sends frames of each format from the host and compares; whether QEMU 6.2's host bridge passes ESI into the format word is not verified, so the test reports the ESI count without asserting it.

QEMU's host bridge enables CAN FD only when the host interface MTU is 72 (`CANFD_MTU`), so `host-vcan.sh` sets `mtu 72`.

## 7. Devctl and canctl

Handled by the driver: `GET/SET_MID`, `GET/SET_MFILTER`, `GET/SET_TIMESTAMP`, `GET_INFO`, `GET_STATS`, `ERROR` (FAULT_STATE word, REC/TEC, ERR_NORM/ERR_FD, STATUS), `SET_TIMING` (nominal; restarts the controller as in section 5), `DEBUG_INFO` (register dump to slog2). Payloads shorter than the command needs are refused with EINVAL before any field is read (`badsize`: SET_MID with 2 bytes, WRITE_CANMSG_EXT with 40, SET_TIMING with 4). `SET_MID` masks the id to the mailbox's format. `SET_TIMING` refuses an SJW larger than either phase segment and nominal rates outside 5 kbit/s to 1 Mbit/s. libcan handles the read and write devctls after the driver's checks (ENOTSUP fall-through, DDK devctl page).

Driver-specific devctls (`src/ctucanfd_devctl.h`): `CTUCAN_DEVCTL_GET_XSTATS` (pulses, deferred batches, unmask errors, held reader notifications, RX flushes, TX outcomes, warning and bus-off events, state), `CTUCAN_DEVCTL_GET_TIMESTAMP64` (section 4), `CTUCAN_DEVCTL_GET_FDSTATS` (section 6), `CTUCAN_DEVCTL_RECOVER` (request bus-off recovery without `-a`), and, in fault-injection builds only, `CTUCAN_DEVCTL_FI` (start a scenario), `CTUCAN_DEVCTL_FI_TICK` (advance it) and `CTUCAN_DEVCTL_FI_PULSES` (fault-injection ticks serviced like pulses); the normal build answers these three with ENOTTY. The xstats reply fills `CAN_DCMD_DATA` (112 bytes in QNX 8.0), so a new counter needs its own devctl.

Controller-wide devctls are served on every mailbox, to any client that can open one: `SET_TIMING` restarts the controller, `SET_TIMESTAMP` moves every reader's time base, `CTUCAN_DEVCTL_RECOVER` ends a bus-off held without `-a`, and `DEBUG_INFO` writes 17 slog2 lines. The driver does not check who the caller is; the device permissions are the only guard (section 7.1). The register dump is limited to one a second, and a call inside that second gets EAGAIN and logs nothing.

### 7.1 Device permissions

Checked on a QNX 8.0 x86_64 target in QEMU, with the driver started by root and no secpol policy loaded:

- libcan creates `/dev/can1/rx0` as `r--r-----` and `/dev/can1/tx1` as `-w--w----`, both owned by root and group 0.
- A user outside group 0 (uid 1000, gid 1000) gets EACCES on both paths in every open mode. A non-root user in group 0 can open rx0 read-only and tx1 write-only.
- The open mode does not limit devctls. Through rx0 opened read-only and through tx1 opened write-only, uid 1000 in group 0 got EOK for `GET_INFO`, `SET_TIMING` (which restarts the controller) and `CTUCAN_DEVCTL_RECOVER`.
- libcan calls the driver's callback as `devctl(CANDEV *, io_devctl_t *)`, with no resource manager context, receive id or OCB, so the driver cannot tell who the caller is.
- `CANDEV.attr` is an `iofunc_attr_t`, so the driver could set the node mode, owner and group before `can_resmgr_create_device()`. This has not been tried.
- The driver runs as uid 0 and gid 0. `slay dev-can-ctucanfd` run as uid 1000 did not stop it.

The stock `canctl` works against the driver: `canctl -u1,tx1 -i` printed `Message queue size: 64`, `Bitrate: 500000 Baud`, `Bitrate prescaler: 4`, `Sync jump width: 6`, `Time segment 1: 43`, `Time segment 2: 6`. canctl's `-w` takes a raw MID, so a standard id must be shifted left by 18.

## 8. Errors, bus-off and fault injection

Enabled interrupts: EWLI, FCSI, BEI (unless `-E`), DOI (plus RBNEI and TXBHCI).

- BEI: the ERR_CAPT error type goes to the matching stats counter (bit, CRC, form, ACK, stuff).
- EWLI fires when the warning limit is reached and when both counters fall below it again (datasheet). The driver follows STATUS.EWL for this, apart from FAULT_STATE, so a warning that leaves FAULT_STATE at error active is still counted (`error_warning_state_count`, `ewl_up`, `ewl_down`).
- FCSI: FAULT_STATE (error active, error passive, bus-off) is compared with the last state; error passive and bus-off are counted and logged with TEC and REC.
- Bus-off policy: TX admission stops at once and stays stopped until FAULT_STATE reads error active; a reading of none or of error passive does not release it (`fi_busoff_latch`: the hold was still set while FAULT_STATE read passive). Frames in TXT buffers are aborted at the point of bus-off and get the TX wait's abort phase, at most 20 ms (section 5); what is still not final then is given up and counted (`tx_abort_forced`). The wait is not a sleep in the service batch: the step after the batch retires the aborts that are done, and the driver's own wait timer ends the phase at 20 ms, so no later traffic or fault-injection tick is needed. `fi_busoff_abort_notick` runs with no fault-injection ticker and no traffic and reads the counters once, 300 ms later; `fi_busoff_stuck_abort` adds recovery afterwards. Frames in libcan's queues stay queued, and once a queue is full writers get EAGAIN from libcan. Recovery: with `-a` the driver writes COMMAND.ERCRST as soon as the abort phase ends (the core rejoins after 128 times 11 recessive bits); without it the core stays bus-off until `CTUCAN_DEVCTL_RECOVER` or a `SET_TIMING` restart.
- Integration hold (`integ_hold`, section 3 step 7): kept apart from the bus-off hold, so the bus-off counters and log lines stay true. It is set after `ctucan_hw_start()` at start-up and in every restart when FAULT_STATE reads bus-off, and `GET_XSTATS` state bit 12 shows it. It ends at FCSI with error active or by the single read of FAULT_STATE where TX would be admitted (a write, a TXBHCI service, a FAULT_STATE change, the end of a TX wait). It is not counted as a bus-off recovery (`busoff_recovered`); the number of times it was set is only in slog2 and the register dump, because the xstats reply is full. It does not change the TX wait or a deferred restart: a restart that ends in `restart_now()` sets it again like the first start. The poll runs only when something calls the TX path, so one frame queued with no later write or interrupt waits for the next such event on a core that raises no FCSI. It was checked only on the host fake core (`tests/host/test_integ_hold.c`), which models the integration phase. QEMU 6.2 has no integration phase and reads FAULT_STATE as 0 (section 1), which is not bus-off, so there the hold is never set and behaviour is unchanged. The host fake core reads 0 after a reset by default for the same reason, and the test checks that a reading of 0, error active or error passive at start and after a restart holds nothing. It was not run on a core that integrates.
- Bus-off check before Set ready: `tx_kick()` reads FAULT_STATE once before it fills a TXT buffer or issues a Set ready command, when TX is admitted, a frame is queued and a buffer is free (the same read serves the integration hold's poll). If it reads bus-off, no frame goes in that kick: they stay queued in libcan, and `fs`, `busoff_hold` and the counters are not touched, so the FCSI that follows is still seen as a change and `error_event()` does the usual bus-off work. This covers a TXBHCI pass or a client write that comes before that FCSI. A reading without bus-off, such as QEMU 6.2's 0, changes nothing, and a kick with nothing to send reads nothing. What remains is the few register accesses between this read and the command, which no driver can close. The datasheet states what a Set ready does at bus-off only for the integration phase. This was checked only on the host fake core (`test_driver`, `body_busoff_before_fcsi`), which aborts a Set ready at bus-off when TBFBO = 1 only under `fake_integrate`; it was not run on QNX or on a core with TBFBO = 1.
- A TXT buffer that ends in "TX failed" is retired and counted as a frame error. By default the driver sets no retransmission limit, so "TX failed" comes from bus-off or from a mode that cannot send, such as bus monitoring (`-L`; datasheet 2.14.5). At bus-off the core moves every buffer in Ready, TX in progress or Abort in progress to "TX failed" at once, because the driver keeps SETTINGS.TBFBO at its reset value 1 (datasheet 2.9.6 and 3.1.4). With TBFBO = 0 the buffer in use would become Ready again and send after reintegration. QEMU 6.2 models neither case, so this path was checked only with TX_STATUS values set by the host unit tests, and not on a core that fails its buffers. With no other node to acknowledge, an error-passive transmitter's error counter stops rising on ACK errors (ISO 11898-1 fault confinement), so it never goes bus-off: the frame is retransmitted for ever, with a bus error interrupt for each attempt. `-R n` sets SETTINGS.RTRLE and RTRTH = n (SETTINGS [4:1], word bits 20:17, as in datasheet 3.1.4): a frame then ends in "TX failed" after its first attempt and n retransmissions, and the next frame goes. `-E` leaves BEI out of the enabled interrupts; warnings, error passive and bus-off still interrupt. Both are off by default, because a limit drops frames that a node coming back would have received, and without BEI the per-type error counters stay at zero. The retransmission limit was checked only as register values, by the host unit tests and in a register dump under QEMU 6.2, and not as bus behaviour, because QEMU models no acknowledgement errors or retransmission. `-E` was checked the same way, as INT_ENA without BEI.

QEMU 6.2 models none of this (section 1), so the fault-injection build (`make FI=1`, `src/ctucanfd_fi.c`) overlays scripted values on the registers the service loop reads (INT_STAT, STATUS.EWL, FAULT_STATE, REC/TEC, TX_STATUS, YOLO, RX_DATA) and watches the commands it writes (COMMAND.ERCRST, TX_COMMAND, MODE.RST, INT_STAT acks). The script advances on every interrupt pulse and on `CTUCAN_DEVCTL_FI_TICK`, which a test client (`canfd-test fitick`) sends every millisecond. Injected status bits never reach the interrupt line, so a tick that finds an enabled injected bit runs the interrupt path itself: the same `service()` batch and `finish_pulse()` output toggle as a pulse, without `InterruptUnmask()`, because nothing was masked for it (`CTUCAN_DEVCTL_FI_PULSES` counts these). A devctl cannot hand mailboxes back to libcan, so if frames reached blocked readers during a tick, RBNEI stays set and the next interrupt pulse wakes them. Earlier versions handled injected events in a separate copy of the error and TX branches, so the end-to-end fault-injection tests did not run the pass loop, the RX budget next to error work or the output toggle; `tests/host/test_fi.c` checks that they do now. The `fi_*` tests passed on a target with this change (`docs/TESTS.md`). Scenario OFF and a soft reset of the core clear every overlay (`fi_state_clear`). The normal build answers the fault-injection devctls like any unknown command, with ENOTTY (`fi_rejected_normal`).

QEMU sends a frame on the bus the moment its TXT buffer is set ready, so a held completion or an abort changes only the driver's view of the frame. `fi_txdelay`, `fi_tx_budget`, `fi_quiesce`, `fi_busoff_stuck_abort` and the frames counted as aborted show the driver's bookkeeping (admission, queueing, ordering of its own work, counting, recovery); no frame in them was delayed or cancelled on the wire. The bus-off tests show that no frame is set ready while TX is held, because QEMU would have sent it. Error counters and fault confinement transitions are scripted by the injector.

## 9. Restart and recovery

SIGTERM: libcan "registers libcan's signal handler" and `can_resmgr_start()` "blocks until the driver is terminated by the SIGTERM signal" (DDK implementation page). The driver then stops the wait timer, stops TX admission, and runs the TX wait (section 5) to its end: a wait already on keeps its phase, and a pending restart or recovery request is dropped. This is the one place where the driver sleeps (200 us between steps, at most two 20 ms phases): it runs after `can_resmgr_start()` has returned, off libcan's loop, when no client is served any more, so no client or interrupt waits on it. Then the driver disables the core, detaches the interrupt, destroys the devices, calls `can_resmgr_fini()` and unmaps. The `sigterm` test sends `slay dev-can-ctucanfd` and finds `stopped: tx ...` in slog2 and `/dev/can1` gone.

Supervisor: HAM is not in the target image or the SDP's target tree, so `tools/ctucan-supervisor.c` restarts the driver. The driver leaves its parent once it is running: a shell's `wait` on its pid returned at once while the same pid kept running. The supervisor asks the process manager for a pulse on every process death (`procmgr_event_notify(PROCMGR_EVENT_PROCESS_DEATH)`) and checks `kill(pid, 0)`, with a 100 ms poll as a fallback. Ready means that `/dev/can1/tx1` is served by the pid the supervisor started (`ConnectServerInfo()` on the connection) and that this process answers `CAN_DEVCTL_GET_INFO`. The probe runs in a forked child that reports through a pipe; the supervisor waits 200 ms for it and then kills and abandons it, so a server that accepts the open and never replies cannot stall the supervisor (`supervisor_hang`, with `tools/test-hangsrv.c` as that server). A driver that is not ready within 3 s (`-r`) is killed and started again; spawn failures, deaths and timeouts all count against `-n`; restarts back off from 50 ms to 1 s. `supervisor_readiness`: a stand-in that never serves the path was killed after 300 ms three times and the supervisor stopped at `-n 2`; with an older driver still serving the path, the new child was not taken as ready; a missing driver binary failed to spawn three times and counted against `-n 2`.

Clients: ecu-sim reopens its devices every millisecond while the driver is away (section 10a).

Result (`restart_under_load`, `docs/test-results.txt`): supervisor, ecu-sim at a 1 ms period on id 0x2F8, host load of 500 frames/s of 64 bytes into QNX, three `slay -s KILL dev-can-ctucanfd` 2 s apart, `candump -L` on the host. Telemetry resumed after each kill, the driver was ready again each time, and ecu-sim reopened its device each time. Frames in flight or queued in the killed driver can be lost; the test checks that telemetry resumes, not that no frame is lost. Target timings omitted. Run the example locally for full output.

Result with ecu-sim's default 10 ms period (codelab step 9, `codelab/DRYRUN.md`): supervisor, telemetry on id 0x18F, no other traffic, one `slay -s KILL dev-can-ctucanfd`, `candump -L` on the host. Telemetry resumed, with the one frame due while no driver ran skipped.

## 10. Testing in QEMU

```
scripts/host-vcan.sh vcan0                 # vcan module, mtu 72, link up
qtarget tc create; qtarget tc stop         # any mkqnximage target (README: plain mkqnximage)
scripts/qemu-can.sh ~/targets/tc vcan0     # same QEMU args + CAN bus + ctucan_pci + bridge
scripts/test-suite.sh tc vcan0 tc2         # builds both variants, gate test, all of ctutest.py (tc2: section 10b)
```

`qemu-can.sh` takes the exact `QEMU Command:` line mkqnximage logged, swaps `-nographic` for `-display none -daemonize` (QEMU refuses the pair), adds a monitor socket and appends the CAN options. The pidfile stays `output/qemu.pid`, so `qtarget status|ssh|stop` keep working.

`gate-test.sh` is the quick check: one 64-byte CAN FD frame and one classic frame each way, compared complete, and a paced burst of 400 sequenced 64-byte frames checked byte for byte by `canfd-test seqrecv`. `tests/ctutest.py` holds the end-to-end tests (`--list` prints them); the host side uses a raw SocketCAN socket or `candump -L` and checks complete frames and sequence numbers. The last full run, with every result line, is `docs/test-results.txt` (commit c9c7745, from a clean clone with `QTARGET=scripts/qtarget-lite.sh`, targets tc and tc2: gate test and 41 of 41 tests passed, the older 41-test record; the suite has 43 tests today, see docs/TESTS.md; every copied binary checked by md5 on both targets). The README lists what the tests cover.

Not tested: a physical bus between nodes (section 10b joins two QEMU targets through the host's vcan), hardware acceptance filters (QEMU has none, section 4.1), an unrelated device sharing the interrupt line (the line is not shared on tc; `pidin irq` shows only this driver on IRQ 10), and anything on silicon or ARM.

## 10a. ecu-sim

`tools/ecu-sim.c` is a small simulated battery-management ECU on QNX. A SCHED_FIFO thread (priority 30) sends one 64-byte CAN FD telemetry frame on id 0x18F every 10 ms with absolute deadlines (`clock_nanosleep(TIMER_ABSTIME)`): sequence number, time since start, pack voltage and current, state of charge and health, highest cell temperature, 16 cell voltages, its reopen count, and a CRC-8 (polynomial 0x1D) over the first 63 bytes. A period that is already over when the thread wakes is skipped and counted, so the sequence number counts periods. A second thread answers one diagnostic request: classic frame `7DF#02015B` (OBD-II service 01, PID 0x5B, battery pack remaining life, SAE J1979) gets `7E8#03415Bxx0000000000` with xx = state of charge * 255 / 100. Both threads reopen their device every millisecond after the driver goes away. The second thread also runs an echo service for round-trip tests: a data frame on 0x1E0 goes back unchanged on 0x1E8.

Result on tc (`ctutest.py ecu_sim`, 30 s, `candump -L vcan0,18F:7FF,7E8:7FF` on the host, `docs/test-results.txt`): 3032 telemetry frames, CRC and sequence clean; ecu-sim reported 0 missed periods. The diagnostic request sent from a raw socket was answered with the right reply. Timing figures are omitted; the timestamps are those of QEMU's host bridge on vcan0, and QEMU 6.2 models no bit timing.

## 10b. Two QNX nodes

A second target with its own `ctucan_pci` board, started by `qemu-can.sh` on the same `vcan0`, is a second node. Each QEMU has its own CAN bus object and its own SocketCAN bridge; the host's vcan delivers each frame to every other socket on the interface, so a frame from node 1 reaches node 2's QEMU and `candump`, and a QEMU does not get its own frames back. There is no arbitration, acknowledgement, error signalling or bit timing between them.

`two_nodes` (`ctutest.py --peer tc2`): the drivers on both targets start with the defaults; ecu-sim runs on tc; `canfd-test tester /dev/can1/rx0 /dev/can1/tx1 30` runs on tc2; `candump -L` on the host records ids 18F, 1E0, 1E8, 7DF and 7E8. The tester checks every telemetry frame (64 bytes, CRC-8, sequence), sends a 64-byte echo request on 0x1E0 every 10 ms and times its reply on 0x1E8 on tc2's clock, so the two guests' clocks need not agree, and sends 7DF#02015B once a second. The host side checks that `vcan0` carried every telemetry period without a hole, that the tester's range is inside it with nothing missing, that every echo request and reply on `vcan0` has the right sequence and all 64 bytes, with BRS, and that ecu-sim's counts match. Result (`docs/test-results.txt`): 3094 of 3094 telemetry frames; 3000 of 3000 round trips; 30 of 30 diagnostic answers. The timings are omitted. Run the example locally for full output. Any timing on this setup is QEMU timing on the Linux host.

The codelab (`codelab/qnx-canfd-qemu.md`) walks through the same setup by hand.

## 11. Known limits

- Tested in QEMU 6.2 only. QEMU has no bit timing, error counters, fault confinement or bus timing.
- By default no retransmission limit is set, so a frame nobody acknowledges is retransmitted until it is aborted, and each attempt raises a bus error interrupt on libcan's thread. `-R` sets a limit and `-E` turns the bus error interrupt off; neither has been seen to work on a bus (section 8).
- The error and bus-off paths are tested only through the fault injector, which plays scripted register sequences to the driver (section 8).
- The driver compiles and links for aarch64le. Our own runs are all x86_64; one user outside the team ran it in an aarch64le guest under KVM (pull request #18). On aarch64 each register access is one `ldr` or `str` with a plain base register, which KVM can emulate (`ctucan_mmio_rd32()` and `ctucan_mmio_wr32()` in src/ctucanfd_hw.h). Register access ordering and posted-write completion on ARM have not been reviewed beyond the INT_ENA read-back before each unmask (section 3.2).
- One active core per board: both cores of QEMU's board drive one interrupt line, and each core raises or lowers it on its own, so two driver instances on one board can lose interrupts. A second node needs a second board.
- A shared interrupt line is handled in code (a pulse with nothing pending is counted as `spurious` and unmasked) but not tested: on tc only this driver is attached to IRQ 10 (`pidin irq`).
- Interrupt pulses are not authenticated. Any process allowed to open `/dev/can1/*` can send a pulse with the interrupt code; with nothing masked the kernel refuses the unmask and the driver counts it, but a pulse that arrives while a real interrupt is pending would make the driver unmask early and the real pulse's unmask then fails (counted). The device permissions are the only guard.
- Software acceptance filtering only; the core's hardware filters are not used, because QEMU 6.2 has none to test against (section 4.1).
- Two nodes are two QEMU targets joined by the host's vcan; no physical CAN bus was used (section 10b).
- Per-frame FDF, BRS and ESI are not reported to clients (section 6).
- A `SET_TIMING` restart reads the RX FIFO out before the reset. Frames that arrive while the core is off the bus or in reset are not received; a FIFO flushed for a bad format word is counted in `rx_flushed` as before.
- With frames in TXT buffers, `SET_TIMING` replies EOK before the restart has run; the restart's result is visible only through `GET_XSTATS` (state bit 11, `restart_fail`) and slog2 (section 5).
- The 32-bit frame timestamp wraps every 2^32 us, about 71.6 minutes (section 4); `CTUCAN_DEVCTL_GET_TIMESTAMP64` does not wrap.
- Any client that can open any mailbox can restart the controller (`SET_TIMING`), move the time base (`SET_TIMESTAMP`) and end a held bus-off (`CTUCAN_DEVCTL_RECOVER`); libcan gives the driver no caller identity, and the open mode does not limit devctls, so the node mode and group are the only guard (section 7.1).
- A restart inside an interrupt pulse can leave RX readers blocked. The restart drains the FIFO into the mailbox queues and the reset clears RBNEI, so if more reader returns are due than the report budget of 64, the driver waits for an interrupt that does not come, and the readers beyond the budget stay blocked until the next frame arrives. A host test with the budget set to 1 reproduces it; the QNX tests do not reach it.
- Devctl latency has no upper bound: a sustained interrupt load at a priority above the clients' can delay them (section 3.2).
- A driver restart is not lossless: frames in flight or queued in the killed driver can be lost (section 9).

## 12. Defects found and fixed

Each row is a defect found in an earlier version of the driver or its tools, how it was fixed, and the test that shows the fix.

| Defect | Fix | Test |
|---|---|---|
| Interrupt service had no bound per pulse, and unmasks were not accounted | Bounded batches per pulse and one checked `InterruptUnmask()` per pulse; the driver sends itself no pulses (section 3.2) | `burst_batches`, `fi_batches`, `spoofed_irq_pulse` |
| An event between the last status read and the unmask left the line high, and no new interrupt came | The core's interrupt output goes off before the unmask and on after it, so pending status raises the line again (section 3.3) | the paced burst in `gate-test.sh`; `rearm_pending` counts the cases |
| Readers stayed blocked while their mailbox held frames | A mailbox is returned while it has frames and blocked readers; returns left over hold RBNEI for the next pulse | `readers`, `fi_reader_budget` |
| A return that woke nobody was dropped and RBNEI released | The notification is kept for up to 8 pulses, then the queued frames are dropped, counted and logged | `fi_reader_nowake` |
| TXT buffers could be reused before they were final, and an unexpected Empty went unseen | Writability checked before each write, the driver's own record per buffer, Empty while in flight counted | `fi_txdelay`, `write_path` |
| TX completions were lost when the RX budget ran out, and one pass read TX_STATUS several times | TX retirement runs outside the RX budget, from one TX_STATUS snapshot per pass | `fi_tx_budget`, `fi_tx_order` |
| The warning level was read from FAULT_STATE only, and DOI was cleared before DOR | STATUS.EWL is tracked on its own; DOR is cleared before DOI | `fi_warn`, `fi_passive` |
| Any FAULT_STATE other than bus-off released a bus-off, and the abort wait had no bound | TX is held until FAULT_STATE reads error active; aborts are given up at 20 ms | `fi_busoff_latch`, `fi_busoff_stuck_abort`, `fi_busoff_auto`, `fi_busoff_manual` |
| The abort deadline depended on traffic or on the fault-injection tick | The abort phase ends at 20 ms at the latest; first by a bounded wait at the point of bus-off, now by the driver's wait timer (section 8) | `fi_busoff_abort_notick` |
| Bus-off and a `SET_TIMING` restart slept on libcan's thread while waiting for TXT buffers (up to 20 and 40 ms), so no client or interrupt was served then | The TX wait is a state machine continued by pulses, devctls, writes and a one-shot timer whose helper process sends `CTUCAN_DEVCTL_TIMER`; the restart is deferred until the wait ends; only shutdown, off libcan's loop, still sleeps (sections 5, 9) | `tests/host/test_driver.c` (`test_tx_wait`); `fi_busoff_abort_notick`, `fi_quiesce`; `freeze_free` and `kill_storm` on a target (docs/TESTS.md) |
| An RX word count was consumed before it was checked | The format word is checked against its DLC first, and the FIFO is flushed on any mismatch (section 4) | `fi_rx_corrupt`, `tests/host/test_frames.c` |
| The id format was guessed from the id bits, RTR frames that need CAN FD were accepted, short devctl payloads were read, and SJW was checked against one phase segment | `-x` sets the id format, such RTR frames are refused, payload sizes are checked first, SJW is checked against both segments | `ids`, `extended_mailbox`, `rtr`, `devctl_sizes`, `timing` |
| Start-up ignored the core count, device creation results and a reset timeout | BAR0's core count is checked (`-c 2` refused, checked by hand), every result is checked with unwinding, and a reset timeout fails start-up and restart | `fi_reset_retry`, `sigterm` |
| A successful reset retry left the core marked as stopped | `hw_started` is set only after a successful reset and start | `fi_reset_retry` |
| After a failed reset, each pulse turned the core's output on again, so pulses kept coming | The output stays off while the core is stopped; the pulse is still unmasked | `fi_reset_storm` |
| A failed `InterruptDetach()` leaked an interrupt attachment | The second attachment is gone; the driver attaches once | none |
| Fault-injection state survived scenario OFF and a reset | OFF and a reset clear every overlay | `fi_state_clear` |
| The normal build accepted the fault-injection devctls | It answers them like any unknown command | `fi_rejected_normal` |
| The supervisor trusted the path name, waited for ever and ignored spawn failures | It checks the server pid and a bounded `GET_INFO`, kills and restarts on timeout, and counts spawn failures | `supervisor_readiness` |
| The supervisor's readiness probe could hang on a server that never replies | The probe runs in a forked child that is abandoned at 200 ms | `supervisor_hang` |
| A SIGTERM during the supervisor's restart delay still started a driver | The loop checks the stop flag again after the delay | `tests/host/test_supervisor.c`; not run on a target |
| With three TXT buffers, the TX ring's 32-bit counters mapped two frames to one buffer at their wrap, and one frame was never sent | Buffer indices and a count replace the running counters | `tests/host/test_driver.c` (`test_tx_wrap`); on a target with a build outside the repository that starts the ring at its last buffer |
| A failed copy could leave an old binary on the target | The gate test and the suite compare the md5 on the target with the build after every copy | every run |

Still open:

- ARM register access ordering is not reviewed, and our own runs are all x86_64; the one ARM run is an outside user's (section 11).
- Interrupt pulses are not authenticated (section 11); `spoofed_irq_pulse` shows the refused unmask.
- Devctl latency has no upper bound (sections 3.2, 11).
- `restart_under_load` failed about one run in five with a fourth telemetry gap over the test's 5 ms limit; the cause was not traced. The slow-TX log lines (section 5) and ecu-sim's overrun lines are there to tell the hypotheses apart (docs/TESTS.md).
- No end-to-end test overruns the RX FIFO; the DOR-before-DOI order is checked only by the host unit tests (`test_driver`).
- The unwinding of a partial start-up is not exercised by a test.
- Hardware acceptance filters (section 4.1) and an explicit interrupt thread (section 3.4) are not done.

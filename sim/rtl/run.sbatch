#!/bin/bash
# Co-simulation of src/ctucanfd_hw.c (not changed) against the RTL of the CTU CAN FD
# core, inside the core's own VHDL test bench (VUnit and NVC).
# One Slurm job.
#
# Folder layout on the cluster (all under my lane):
#   $ROOT/code/src/ctucanfd_hw.c, ctucanfd_hw.h, ctucanfd_regs.h
#   $ROOT/code/tests/host/shim/...
#   $ROOT/code/sim/rtl/...                 (this file, bridge.c, qnx_seq_ftest.vhd, ...)
#   $ROOT/ctu                              CTU CAN FD at tag v2.7, cloned on the login node
#   $ROOT/image/digital-simulation.sif     pulled on the login node
#   $ROOT/logs
# The compute node may have no network, so clone and pull are done on the login node
# (commands in README.md). This job stops with a message when either is missing.
#
# Steps:
#   0  versions: nvc --version, VUnit version, pinned commit
#   1  build bridge.so with the cluster's own cc
#   2  copy qnx_seq_ftest.vhd into a working copy of the CTU repo and register it
#   L  list: run.py $TARGET --list, logged; the job stops when a test name is not listed
#   S1 smoke 1: CTU's own device_id feature test
#   S2 smoke 2: scenario 1 (qnx_seq_s1)
#   S3 scenarios 2 to 8 (with QNX_EXP=drvbt: scenario 3 only)
#   9  summary
#
#SBATCH --job-name=qnx-rtlsim
#SBATCH --partition=short
#SBATCH --time=02:00:00
#SBATCH --cpus-per-task=4
#SBATCH --mem=8G
#SBATCH --output=logs/%x-%j.out

set -u
# Submit from the work folder (it holds code/, ctu/, image/ and logs/), or set QNX_SIM_ROOT to it.
# QNX_SIM_ENV may name a file with cache settings to source first.
if [ -n "${QNX_SIM_ENV:-}" ]; then source "$QNX_SIM_ENV"; fi

ROOT=${QNX_SIM_ROOT:-${SLURM_SUBMIT_DIR:-$PWD}}
CODE=$ROOT/code
CTU=$ROOT/ctu
SIF=$ROOT/image/digital-simulation.sif
W=$ROOT/ctu-work
JOB=${SLURM_JOB_ID:-manual}
LOGDIR=$ROOT/logs
FULL=$LOGDIR/rtlsim-$JOB.full.log
LINES=$LOGDIR/rtlsim-$JOB.qnxsim-lines.txt
BRIDGE=$CODE/sim/rtl/bridge.so
IMAGE_REF='ghcr.io/selosys/digital-simulation@sha256:2c62602b0d92f64c3a0658a4e4a5f331892f18d951668b10953ea80a262bedff'
CTU_COMMIT=b76a8888ecd10d2a1f38590eadfc8a3dc2394b48
TARGET=tb_rtl_medium_asic_max_feature
# The CTU flow (sim/ts_sim_config.yml, every target) expands $CTU_TB_TOP_TARGET for the source lists.
# Value of .gitlab-ci.yml line 12; it is the target of ts_sim_config.yml line 59 (RTL DUT + VUnit bench).
export CTU_TB_TOP_TARGET=tb_ctu_can_fd_rtl_vunit
LIBLOAD='--load=main_tb/iso-16845-compliance-tests/build/Debug/src/cosimulation/libNVC_VHPI_COSIM_LIB.so'

# Experiment switch: empty (the plain harness), ssp, modewait or drvbt. Set it with
# sbatch --export=ALL,QNX_EXP=ssp run.sbatch. It goes to make as EXP=, which sets a compile time flag.
# With drvbt the job runs the two smoke tests and scenario 3 only: the experiment changes nothing else.
QNX_EXP=${QNX_EXP:-}
EXP_TEXT=${QNX_EXP:-none (plain harness)}

mkdir -p "$LOGDIR"
: > "$FULL"
: > "$LINES"

say() { echo "RTLSIM $*" | tee -a "$FULL"; }

die() { say "STOP: $*"; exit "${2:-2}"; }

# Insert the lines of file $3 after the one line of file $1 that equals "$2" exactly.
# The line must occur exactly once, else the job stops: the cluster copy then differs from v2.7.
insert_after() {
    local f=$1 anchor=$2 snip=$3 n
    n=$(grep -cxF -- "$anchor" "$f")
    [ "$n" = 1 ] || die "anchor found $n times (need 1) in $f: $anchor" 4
    awk -v a="$anchor" -v s="$snip" '{ print } $0 == a { while ((getline l < s) > 0) print l; close(s) }' "$f" > "$f.new" \
        && mv "$f.new" "$f"
}

run_in_sif() {
    apptainer exec --bind "$ROOT:$ROOT" --pwd "$W/test" "$SIF" env VUNIT_SIMULATOR=nvc "$@"
}

# VUnit full name of a test. The bench has no run("...") cases: test/run.py (the end of
# load_tgt_tlf) does tb.add_config(test["name"], ...), so the name of a test is the library,
# the entity and the name from the test list file, and nothing else.
VU_PREFIX=ctu_can_fd_tb.tb_top_ctu_can_fd

# One CTU test by name. The output goes to the full log and to a log of its own.
# VUnit colours its lines (ESC [ 32;1m before and ESC [ 0m after the word pass), which broke the
# search for "pass <name>" in job 599413. The colour codes are cut out of the logs here.
# Returns 0 only when run.py exited 0, the log has the VUnit line "pass <full name>", and
# the log does not say "No tests were run". Else it returns 1 (or the exit code of run.py).
run_test() {
    local name=$1 rc tl="$LOGDIR/rtlsim-$JOB.$1.log"
    say "RUN $name"
    run_in_sif python3 run.py "$TARGET" "$VU_PREFIX.$name" -v 2>&1 | sed -u -E 's/\x1b\[[0-9;]*[A-Za-z]//g; s/\r$//' | tee "$tl" >> "$FULL"
    rc=${PIPESTATUS[0]}
    say "EXIT $name $rc"
    if grep -q 'No tests were run' "$tl"; then
        say "FAIL $name: the log says: No tests were run (the name $VU_PREFIX.$name did not match)"
        return 1
    fi
    if ! grep -Eq "pass .*$VU_PREFIX\.$name([ (]|\$)" "$tl"; then
        say "FAIL $name: no VUnit line 'pass $VU_PREFIX.$name'"
        [ "$rc" = 0 ] && rc=1
        return "$rc"
    fi
    return "$rc"
}

# ---------------------------------------------------------------- step 0
say "step 0: host and pins"
say "node $(hostname)"
say "experiment: $EXP_TEXT"
case "$QNX_EXP" in
    ''|ssp|modewait|drvbt) ;;
    *) die "QNX_EXP must be empty, ssp, modewait or drvbt, not '$QNX_EXP'" 6 ;;
esac
[ -s "$SIF" ] || die "image missing: $SIF. On the login node: apptainer pull $SIF docker://$IMAGE_REF"
[ -d "$CTU/.git" ] || die "CTU clone missing: $CTU. On the login node: git clone --depth 1 --branch v2.7 https://github.com/Logic-Design-Services/CTU-CAN-FD $CTU"
HEAD=$(git -C "$CTU" rev-parse HEAD)
say "CTU HEAD $HEAD"
[ "$HEAD" = "$CTU_COMMIT" ] || die "CTU HEAD is not the pinned commit $CTU_COMMIT" 3
say "apptainer $(apptainer --version 2>&1 | head -n 1)"
say "image $IMAGE_REF"
say "--- nvc --version (in the image)"
apptainer exec "$SIF" nvc --version 2>&1 | tee -a "$FULL"
say "--- VUnit version (in the image)"
apptainer exec "$SIF" python3 -c 'from vunit import about; print("vunit", about.version())' 2>&1 | tee -a "$FULL"
apptainer exec "$SIF" pip3 show vunit-hdl 2>&1 | head -n 3 | tee -a "$FULL"
say "--- host cc"
cc --version 2>&1 | head -n 1 | tee -a "$FULL"

# ---------------------------------------------------------------- step 1
say "step 1: build bridge.so with the host cc"
for f in src/ctucanfd_hw.c src/ctucanfd_hw.h src/ctucanfd_regs.h sim/rtl/bridge.c sim/rtl/bridge.h \
         sim/rtl/checks.def sim/rtl/qnx_seq_ftest.vhd sim/rtl/Makefile tests/host/shim/sys/can_dcmd.h; do
    [ -s "$CODE/$f" ] || die "missing in the uploaded code: $f"
done
make -C "$CODE/sim/rtl" clean bridge.so EXP="$QNX_EXP" 2>&1 | tee -a "$FULL"
[ -s "$BRIDGE" ] || die "bridge.so was not built" 5
nm -D "$BRIDGE" 2>&1 | grep -E ' T (qnx_|ctucan_rd|ctucan_wr)' | tee -a "$FULL"

# ---------------------------------------------------------------- step 2
say "step 2: working copy of the CTU repo and registration of the test"
rm -rf "$W"
cp -a "$CTU" "$W"
cp "$CODE/sim/rtl/qnx_seq_ftest.vhd" "$W/test/main_tb/feature_tests/qnx_seq_ftest.vhd"

SNIP=$(mktemp -d)
echo '    - file: main_tb/feature_tests/qnx_seq_ftest.vhd' > "$SNIP/slf"
echo 'use ctu_can_fd_tb.qnx_seq_ftest.all;' > "$SNIP/use"
: > "$SNIP/branches"
: > "$SNIP/tlf"
for n in 1 2 3 4 5 6 7 8; do
    {
        echo "        elsif (test_name = \"qnx_seq_s$n\") then"
        echo "            qnx_seq_s${n}_ftest_exec(channel);"
    } >> "$SNIP/branches"
    echo "    - name: qnx_seq_s$n" >> "$SNIP/tlf"
done

# 1. the source list: our file goes before feature_test_list_pkg.vhd, which uses it
insert_after "$W/test/slf_tb_common.yml" \
    '    - file: main_tb/feature_tests/ssp_last_crc_bit_error_2_ftest.vhd' "$SNIP/slf"
# 2. the list of feature tests: a use clause and eight branches before the else
insert_after "$W/test/main_tb/agents/feature_test_agent/feature_test_list_pkg.vhd" \
    'use ctu_can_fd_tb.ssp_last_crc_bit_error_2_ftest.all;' "$SNIP/use"
insert_after "$W/test/main_tb/agents/feature_test_agent/feature_test_list_pkg.vhd" \
    '            ssp_last_crc_bit_error_2_ftest_exec(channel);' "$SNIP/branches"
# 3. the test list of the target
insert_after "$W/test/tlf_feature_and_reference.yml" '    - name: device_id' "$SNIP/tlf"
# 4. run.py loads a library from the compliance submodule, which a plain clone does not have.
#    The path is replaced by our bridge.so (the working copy only).
n=$(grep -cF -- "$LIBLOAD" "$W/test/run.py")
[ "$n" = 1 ] || die "run.py: the --load line was found $n times (need 1)" 4
sed -i "s#$LIBLOAD#--load=$BRIDGE#" "$W/test/run.py"
say "run.py now loads $BRIDGE"
grep -n -- '--load=' "$W/test/run.py" | tee -a "$FULL"
rm -rf "$SNIP"

cd "$W/test" || die "no $W/test"

# ---------------------------------------------------------------- list
say "list: run.py $TARGET --list (the names VUnit knows)"
run_in_sif python3 run.py "$TARGET" --list 2>&1 | tee "$LOGDIR/rtlsim-$JOB.list.log" >> "$FULL"
tail -n 12 "$LOGDIR/rtlsim-$JOB.list.log"
for t in device_id qnx_seq_s1 qnx_seq_s2 qnx_seq_s3 qnx_seq_s4 qnx_seq_s5 qnx_seq_s6 qnx_seq_s7 qnx_seq_s8; do
    grep -qxF "$VU_PREFIX.$t" "$LOGDIR/rtlsim-$JOB.list.log" || die "not in the list of VUnit: $VU_PREFIX.$t (the registration or the name is wrong; see the list log)" 12
done
say "all nine test names are listed"

# ---------------------------------------------------------------- smoke 1
say "smoke 1: CTU's own device_id feature test"
run_test device_id
RC_SMOKE1=$?
if [ "$RC_SMOKE1" != 0 ]; then
    say "smoke 1 failed. Next by the plan: the feature target without the compliance library, then the second tool route. Stopping here."
    exit 10
fi

# ---------------------------------------------------------------- smoke 2
say "smoke 2: scenario 1"
run_test qnx_seq_s1
RC1=$?
if ! grep -q 'QNXSIM END scenario 1:' "$LOGDIR/rtlsim-$JOB.qnx_seq_s1.log"; then
    say "scenario 1 did not reach its end: the bridge did not work in the simulator. Stopping here."
    grep 'QNXSIM' "$FULL" > "$LINES"
    exit 11
fi

# ---------------------------------------------------------------- scenarios 2 to 8
declare -A RC
RC[1]=$RC1
if [ "$QNX_EXP" = drvbt ]; then SCEN_LIST="3"; else SCEN_LIST="2 3 4 5 6 7 8"; fi
say "scenarios to run after the smoke tests: $SCEN_LIST"
for n in $SCEN_LIST; do
    run_test "qnx_seq_s$n"
    RC[$n]=$?
done

# ---------------------------------------------------------------- summary
# VUnit stops the simulation at the first failed check_m or error_m of the test bench
# (tb_report_pkg_vunit.vhd:185 to 209). So a scenario is counted as:
#   passed         the QNXSIM END line and the VUnit line "pass <full name>" are both in its log
#   finished, N differ   the END line is there, the pass line is not: all rows were printed and N of
#                        them are DIFF (qnx_seq_ftest.vhd has one check_m after the END line)
#   stopped early  no END line: the run was cut short, rows after the stop are missing, and the
#                  scenario is NOT reported as DIFF
grep 'QNXSIM' "$FULL" > "$LINES"
say "summary per scenario (experiment: $EXP_TEXT)"
NOTPASS=0
TOTAL_DIFF=0
for n in 1 $SCEN_LIST; do
    tl="$LOGDIR/rtlsim-$JOB.qnx_seq_s$n.log"
    has_end=0; has_pass=0
    grep -q "QNXSIM END scenario $n:" "$tl" 2>/dev/null && has_end=1
    grep -Eq "pass .*$VU_PREFIX\.qnx_seq_s$n([ (]|\$)" "$tl" 2>/dev/null && has_pass=1
    nd=$(grep -c ' | DIFF$' "$tl" 2>/dev/null)
    if [ "$has_end" = 1 ] && [ "$has_pass" = 1 ]; then
        say "scenario $n: passed (exit ${RC[$n]}); $(grep "QNXSIM END scenario $n:" "$tl" | tail -n 1)"
    elif [ "$has_end" = 1 ]; then
        say "scenario $n: finished, $nd differ (exit ${RC[$n]}); $(grep "QNXSIM END scenario $n:" "$tl" | tail -n 1)"
        TOTAL_DIFF=$((TOTAL_DIFF + nd))
        NOTPASS=1
    else
        say "scenario $n: stopped early (exit ${RC[$n]}, pass line: $has_pass); rows printed before the stop: $(grep -c 'QNXSIM CHECK' "$tl" 2>/dev/null); last bridge line: $(grep 'QNXSIM' "$tl" 2>/dev/null | tail -n 1 | cut -c1-160)"
        NOTPASS=1
    fi
done
say "DIFF rows in the scenarios that finished: $TOTAL_DIFF (a scenario that stopped early may hide more)"
say "full log: $FULL"
say "bridge lines: $LINES"
say "Copy the logs back, then delete $ROOT on the cluster."
exit "$NOTPASS"

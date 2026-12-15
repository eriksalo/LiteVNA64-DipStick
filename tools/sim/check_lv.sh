#!/usr/bin/env bash
# One check for the PC simulators of the full-screen DipStick: builds and runs
# the LiteVNA 64 simulator (lv_sim.c: the port's real code on a stand-in board)
# and the three dt_sim builds (H4, V2_2, F_V2), all with the address and
# undefined-behaviour sanitizers, as CI does. The LiteVNA script runs twice,
# the second time with a few presses added to one section, to show that its
# sections do not depend on one another, and the eraser file has a short run of
# its own, with its two screens compared too. Then 40,000 made-up sequences of
# presses and taps are held to the rules of holding the jog, in a build without
# the sanitizers (with them that would take minutes), and 2,000 others in the
# build with them. The same sources with the Antenna Guide in them (GUIDE=1 of
# compile.sh) have a script of their own, lv_sim_guide.c, with its own recorded
# screens, and their own made-up presses. The guide that measures, as the
# firmware has it, is built with -DGUIDE_MEASURES=1 and has its script too,
# lv_sim_job.c, and made-up presses and faults against surveys that
# are running; the table of the survey's frequencies in the firmware is held to
# the arithmetic it was made by. The script that works out the firmware's stack
# bound is given made-up images (check_stack_bound.sh). The guide's maths
# (vna_modules/dt_guide_math.c, the file the firmware compiles) has a harness
# of its own, gm_test.c: no screen, only numbers. Linux or WSL with gcc.
# From anywhere:
#   tools/sim/check_lv.sh
# The last line is PASS or FAIL and the exit code says the same. The full
# output of each run is kept in out_lv/log/, the LiteVNA screens in out_lv/.
# A run that takes too long counts as failed. The LiteVNA simulator stops itself
# after 100 s of real time, or 300 s when it runs made-up presses (lv_sim.c);
# this script stops whatever is still there 20 s after that. (Each run takes a
# few seconds here, the made-up presses half a minute; a shared CI machine is
# slower.)
# The LiteVNA simulator's compiler flags are written here and nowhere else.
#
# After a change that is meant to change a screen: look at the pictures in
# out_lv/, then record them with   ./lv_sim --update lv_golden.txt
# (the eraser's two:   ./lv_sim_eraser --update lv_eraser_golden.txt
#  the Antenna Guide's: ./lv_sim_guide --update lv_guide_golden.txt, and
#  python lv_sheets.py lays them out as contact sheets in out_lv/sheets/
#  the measurement job's: ./lv_sim_job --update lv_job_golden.txt)
# Needs python3 too, for the check of the contact sheets' list: without it
# this script fails.
set -u
cd "$(dirname "$0")" || { echo FAIL; exit 1; }
export ASAN_OPTIONS=detect_leaks=0

CC=${CC:-gcc}
SAN="-O1 -g -w -fsanitize=address,undefined -fno-sanitize=object-size -fno-sanitize-recover=undefined"
MOD=../../vna_modules
LV=../../LITEVNA64
# The port's flags as LITEVNA64/compile.sh has them. The build's name and id are fixed ones, so the
# recorded screens do not change with every commit; the id has hex letters, as a real one can
LV_FLAGS="-std=gnu11 -fno-strict-aliasing -fsingle-precision-constant -DDT_V2 -DDT_LITEVNA -DDT_HOST_PORT_ARROW -DDT_BUILD=\"V0.2-sim\" -DDT_BUILD_ID=\"0A1B2C3-sim\" -I$LV -I../.. -I$MOD"
# dt_text() and dt_gfx_begin() pass through the simulator, so the script can read the screen
LV_LINK="-Wl,--wrap=dt_text -Wl,--wrap=dt_gfx_begin"

LIMIT=120        # seconds for one run: 20 more than the LiteVNA simulator gives itself
FUZZ_LIMIT=320   # the same for a run of made-up presses

fails=0
bad() { fails=$((fails + 1)); echo "BAD  $1"; }

# build NAME OUTPUT ARGS...: compile and link one simulator
build() {
  local name=$1 out=$2; shift 2
  rm -f "$out"
  # shellcheck disable=SC2086
  if ! $CC $SAN "$@" -o "$out" -lm > "out_lv/log/build_$out.log" 2>&1; then
    bad "$name: does not build"
    head -n 30 "out_lv/log/build_$out.log"
    return 1
  fi
}
# run NAME PROGRAM ARGS...: passes if it exits 0 in time and prints its ALL PASSED line.
# The output is kept as out_lv/log/PROGRAM.log, or under the name in LOG if that is set
run() {
  local name=$1 prog=$2 log="out_lv/log/${LOG:-$2}.log" rc; shift 2
  [ -x "./$prog" ] || return 1
  timeout -k 5 "$LIMIT" "./$prog" "$@" > "$log" 2>&1; rc=$?
  if [ "$rc" -eq 0 ] && grep -a -q "ALL PASSED" "$log"; then
    echo "ok   $name: $(grep -a "ALL PASSED" "$log" | tail -n 1)"
  else
    if [ "$rc" -eq 124 ] || [ "$rc" -eq 137 ]; then bad "$name: still running after $LIMIT s, stopped (all of it: tools/sim/$log)"
    else bad "$name (all of it: tools/sim/$log)"; fi
    grep -a -A1 "  FAIL \|ERROR\|runtime error\|^FAILED\|golden: can't" "$log" | cut -c1-400 | head -n 60
  fi
}

mkdir -p out out_lv/log || { echo FAIL; exit 1; }
rm -f out_lv/*.ppm out_lv/log/*.log out_lv/guide_sheets.txt out_lv/guide_grid.txt

# shellcheck disable=SC2086
build "LiteVNA 64" lv_sim $LV_FLAGS $LV_LINK lv_sim.c $MOD/dt_screens.c $MOD/dt_gfx.c $MOD/dt_fonts.c $LV/aether/font5x7.c
run "LiteVNA 64" lv_sim --check lv_golden.txt
# Once more, with presses that change nothing added where section 4 starts: the section that makes
# the first calibration. No section of the script may depend on how long an earlier one took or on
# how many presses it made (lv_sim.c, section()), so from section 5 on the two runs must print the
# same: every claim, every figure, every picture's fingerprint and what is in flash.
D=4
LOG=lv_sim_disturbed
run "LiteVNA 64, section $D disturbed" lv_sim --disturb $D
LOG=
later() { sed -n "/^$((D + 1))\. /,\$p" "out_lv/log/$1.log" | grep -a -v '^golden: \|no picture was saved'; }
if grep -a -q "ALL PASSED" out_lv/log/lv_sim.log 2> /dev/null && grep -a -q "ALL PASSED" out_lv/log/lv_sim_disturbed.log 2> /dev/null; then
  if [ -n "$(later lv_sim | head -n 1)" ] && cmp -s <(later lv_sim) <(later lv_sim_disturbed); then
    echo "ok   LiteVNA 64: sections $((D + 1)) and later are the same with section $D disturbed"
  else
    bad "LiteVNA 64: presses added to section $D changed a later section (the plain run <, the disturbed one >)"
    diff <(later lv_sim) <(later lv_sim_disturbed) | cut -c1-300 | head -n 20
  fi
fi

# The eraser file (compile.sh eraser) is the same sources with one flag more: its own short run
# shellcheck disable=SC2086
build "LiteVNA 64 eraser" lv_sim_eraser $LV_FLAGS -DLV_ERASE_ONLY $LV_LINK lv_sim.c $MOD/dt_screens.c $MOD/dt_gfx.c $MOD/dt_fonts.c $LV/aether/font5x7.c
run "LiteVNA 64 eraser" lv_sim_eraser --check lv_eraser_golden.txt

# Made-up presses (lv_sim.c, t_fuzz): 20,000 sequences of jog levels and 20,000 with taps among
# them, from fixed seeds, in a build of the same sources without the sanitizers; then 1,000 of each
# from other seeds in the build with them
SAN_ON=$SAN
SAN="-O2 -w"
# shellcheck disable=SC2086
build "LiteVNA 64 without the sanitizers" lv_sim_fast $LV_FLAGS $LV_LINK lv_sim.c $MOD/dt_screens.c $MOD/dt_gfx.c $MOD/dt_fonts.c $LV/aether/font5x7.c
SAN=$SAN_ON
PLAIN_LIMIT=$LIMIT
LIMIT=$FUZZ_LIMIT
LOG=lv_sim_fuzz
run "LiteVNA 64, 40000 made-up sequences of presses" lv_sim_fast --fuzz 20000
LOG=lv_sim_fuzz_sanitized
run "LiteVNA 64, 2000 more with the sanitizers" lv_sim --fuzz 1000 --salt 1
LOG=
LIMIT=$PLAIN_LIMIT

# The Antenna Guide (compile.sh GUIDE=1, the default). lv_sim above is the build without it
# (GUIDE=0): its screens must stay as recorded. With the guide the main menu has a row more and
# another row highlighted at switch-on, so that build runs the guide's own script, lv_sim_guide.c.
# DT_GUIDE_TEST adds the one test entry that puts a made-up measurement into the guide; the firmware
# is never built with it. The script also compares LITEVNA64/doc/guide-headlines.md with the guide.
# These builds are the guide that measures nothing, whatever GUIDE_MEASURES is in guide_port.c
# (the firmware has 1): a check of the screens, each with a made-up measurement in it.
GUIDE_BASE="-DDT_GUIDE -DGOLDEN_MAX=320 -ffp-contract=off -fno-math-errno"
GUIDE_FLAGS="$GUIDE_BASE -DGUIDE_MEASURES=0"
# shellcheck disable=SC2086
build "LiteVNA 64 with the Antenna Guide" lv_sim_guide $LV_FLAGS $GUIDE_FLAGS -DDT_GUIDE_TEST $LV_LINK lv_sim.c $MOD/dt_screens.c $MOD/dt_gfx.c $MOD/dt_fonts.c $MOD/dt_guide_math.c $LV/aether/font5x7.c
run "LiteVNA 64 with the Antenna Guide" lv_sim_guide --check lv_guide_golden.txt
# The list that run wrote for the contact sheets (lv_sheets.py): all six sheets, every screen saved.
# A check that cannot run has not passed: no python3 here is a failure.
if ! command -v python3 > /dev/null 2>&1; then
  bad "Antenna Guide: no python3 here, so the list for the contact sheets cannot be checked"
elif python3 lv_sheets.py --dry-run > out_lv/log/lv_sheets.log 2>&1; then
  echo "ok   Antenna Guide, the list for the contact sheets: $(tail -n 1 out_lv/log/lv_sheets.log)"
else
  bad "Antenna Guide: the list for the contact sheets is not whole (all of it: tools/sim/out_lv/log/lv_sheets.log)"
  tail -n 5 out_lv/log/lv_sheets.log
fi
# Made-up presses in the guide as the firmware has it, without the test entry: 10,000 sequences of
# jog levels and 10,000 with taps, then 500 of each from other seeds with the sanitizers
SAN="-O2 -w"
# shellcheck disable=SC2086
build "LiteVNA 64 with the Antenna Guide, without the sanitizers" lv_sim_guide_fast $LV_FLAGS $GUIDE_FLAGS $LV_LINK lv_sim.c $MOD/dt_screens.c $MOD/dt_gfx.c $MOD/dt_fonts.c $MOD/dt_guide_math.c $LV/aether/font5x7.c
SAN=$SAN_ON
LIMIT=$FUZZ_LIMIT
LOG=lv_sim_guide_fuzz
run "LiteVNA 64 with the Antenna Guide, 20000 made-up sequences of presses" lv_sim_guide_fast --fuzz 10000
LOG=lv_sim_guide_fuzz_sanitized
run "LiteVNA 64 with the Antenna Guide, 1000 more with the sanitizers" lv_sim_guide --fuzz 500 --salt 1
LOG=
LIMIT=$PLAIN_LIMIT

# The guide as the firmware has it, measuring (LITEVNA64/guide_port.c, GUIDE_MEASURES 1), on the
# stand-in board: calibration, survey and verdict in the script lv_sim_job.c with its own recorded screens, then
# made-up presses, taps and faults against surveys that are running. 11,000 sequences of jog
# levels and 11,000 with taps in a build without the sanitizers and without the test entry (the
# run fails unless a survey was running in 20,000 of them), and 1,000 of each from other seeds in
# the build with the sanitizers.
JOB_FLAGS="$GUIDE_BASE -DGUIDE_MEASURES=1"
# shellcheck disable=SC2086
build "LiteVNA 64, the guide's measurement job" lv_sim_job $LV_FLAGS $JOB_FLAGS -DDT_GUIDE_TEST $LV_LINK lv_sim.c $MOD/dt_screens.c $MOD/dt_gfx.c $MOD/dt_fonts.c $MOD/dt_guide_math.c $LV/aether/font5x7.c
run "LiteVNA 64, the guide's measurement job" lv_sim_job --check lv_job_golden.txt
# The survey's grid is a table in the firmware (LITEVNA64/guide_grid.h): it must be, number for
# number, what the arithmetic of guide_port.c gives, which `lv_sim_job --grid` prints in the
# table's own layout. After a change of the grid:
#   ./lv_sim_job --grid > out_lv/guide_grid.txt, and its lines take the place of the table's
if [ -x ./lv_sim_job ] && ./lv_sim_job --grid > out_lv/guide_grid.txt 2> out_lv/log/guide_grid.log &&
   [ -s out_lv/guide_grid.txt ] && cmp -s out_lv/guide_grid.txt <(sed '1,/^ \*\/$/d' $LV/guide_grid.h | tr -d '\r'); then
  echo "ok   LiteVNA 64, the guide's grid: guide_grid.h holds the $(tr -cd , < out_lv/guide_grid.txt | wc -c | tr -d ' ') points the arithmetic gives"
else
  bad "LiteVNA 64: LITEVNA64/guide_grid.h is not the grid that lv_sim_job --grid prints (tools/sim/out_lv/guide_grid.txt)"
  diff <(sed '1,/^ \*\/$/d' $LV/guide_grid.h | tr -d '\r') out_lv/guide_grid.txt 2>&1 | cut -c1-200 | head -n 6
fi
SAN="-O2 -w"
# shellcheck disable=SC2086
build "LiteVNA 64, the guide's measurement job, without the sanitizers" lv_sim_job_fast $LV_FLAGS $JOB_FLAGS $LV_LINK lv_sim.c $MOD/dt_screens.c $MOD/dt_gfx.c $MOD/dt_fonts.c $MOD/dt_guide_math.c $LV/aether/font5x7.c
SAN=$SAN_ON
LIMIT=$FUZZ_LIMIT
LOG=lv_sim_job_fuzz
run "LiteVNA 64, the guide's measurement job, 22000 made-up sequences against running surveys" lv_sim_job_fast --fuzz 11000
LOG=lv_sim_job_fuzz_sanitized
run "LiteVNA 64, the guide's measurement job, 2000 more with the sanitizers" lv_sim_job --fuzz 1000 --salt 1
LOG=
LIMIT=$PLAIN_LIMIT

# What LITEVNA64/compile.sh takes the firmware's stack bound from (stack_bound.awk), on made-up images
if bash check_stack_bound.sh > out_lv/log/stack_bound.log 2>&1; then
  echo "ok   LiteVNA 64, the firmware's stack bound on made-up images: $(tail -n 1 out_lv/log/stack_bound.log)"
else
  bad "LiteVNA 64: the firmware's stack bound on made-up images (all of it: tools/sim/out_lv/log/stack_bound.log)"
  grep -a "  FAIL \|^FAILED" out_lv/log/stack_bound.log | cut -c1-400 | head -n 30
fi

# The Antenna Guide's maths and its harness, gm_test.c: named cases, each a physical model read
# through a model of the hardware and the real correction, and made-up inputs by the hundred
# thousand. Here every warning stops the build, a double anywhere included, no multiply and add
# may be fused into one operation, and a square root is the processor's own instruction
# (-fno-math-errno): LITEVNA64/compile.sh compiles dt_guide_math.c the same way. It is built twice,
# with the sanitizers and at -O2 without them, and both must work out the same figures to the last
# bit (the digest each prints), as the unit must. The harness also holds
# LITEVNA64/doc/guide-thresholds.md to the table of thresholds, row for row. It runs once more
# with other made-up figures and other noise (--seed): a case of the default run that only held
# by luck would show there. (With some seeds a case lands closer to a rounding step than the
# harness lets any case be, and it says so: these two do not.)
GM_FLAGS="-std=gnu11 -Wall -Wextra -Werror -Wdouble-promotion -Wfloat-conversion -fsingle-precision-constant -ffp-contract=off -fno-math-errno -I$MOD -I$LV"
SAN="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
# shellcheck disable=SC2086
build "Antenna Guide, the maths" gm_test $GM_FLAGS gm_test.c $MOD/dt_guide_math.c
SAN="-O2"
# shellcheck disable=SC2086
build "Antenna Guide, the maths, without the sanitizers" gm_test_fast $GM_FLAGS gm_test.c $MOD/dt_guide_math.c
SAN=$SAN_ON
run "Antenna Guide, the maths" gm_test
run "Antenna Guide, the maths, without the sanitizers" gm_test_fast
for GM_SEED in 2 16; do
  LOG=gm_test_seed_$GM_SEED
  run "Antenna Guide, the maths, other made-up figures (seed $GM_SEED)" gm_test_fast --seed $GM_SEED
done
LOG=
digest() { grep -a -o 'Digest of every figure worked out: [0-9A-F]*' "out_lv/log/$1.log" 2> /dev/null | tail -n 1; }
if [ -n "$(digest gm_test)" ] && [ "$(digest gm_test)" = "$(digest gm_test_fast)" ]; then
  echo "ok   Antenna Guide, the maths: both builds work out the same figures ($(digest gm_test | sed 's/.*: //'))"
else
  bad "Antenna Guide, the maths: the two builds do not work out the same figures ('$(digest gm_test)' and '$(digest gm_test_fast)')"
fi

build "H4" dt_sim -I../.. -I$MOD dt_sim.c $MOD/dt_screens.c $MOD/dt_gfx.c $MOD/dt_fonts.c
run "H4" dt_sim --check h4_golden.txt

build "V2_2" dt_sim_v2 -DDT_V2 -I../.. -I$MOD dt_sim.c $MOD/dt_screens.c $MOD/dt_gfx.c $MOD/dt_fonts.c
run "V2_2" dt_sim_v2

build "F_V2" dt_sim_fv2 -DDT_V2 -DDT_FV2 -DDT_SCALE2=3 -I../.. -I$MOD -I../../NANOVNA_F_V2 dt_sim.c $MOD/dt_screens.c $MOD/dt_gfx.c ../../NANOVNA_F_V2/dt_fonts_x15.c
run "F_V2" dt_sim_fv2

if [ "$fails" -eq 0 ]; then echo PASS; exit 0; fi
echo FAIL
exit 1

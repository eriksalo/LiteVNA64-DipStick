#!/bin/sh
# DipStick for the LiteVNA 64. Needs only arm-none-eabi-gcc (set CROSS to its prefix if it is not on the PATH),
# and awk for the checks at the end of the build with the guide.
#   sh compile.sh          ->  build/LiteVNA64_DipStick-$VERSION-$BUILD_ID.bin: with the Antenna Guide (GUIDE=1, the default),
#                              kind -guide, or built with GUIDE=0 without it, kind -noguide
#   sh compile.sh info     ->  build/LiteVNA64_Info-$VERSION-$BUILD_ID.bin: writes nothing; shows option bytes and bootloader facts (stack at 224 KB)
#   sh compile.sh eraser   ->  build/LiteVNA64_Eraser-$VERSION-$BUILD_ID.bin: only clears DipStick's saved data (before going back to stock)
# Beside each image goes <name>.bin.sha256. `python lv_flash.py check --file <name>.bin` says what a file is.
#   VERSION   the milestone, shown on the About screen: 11 characters at most
#   BUILD_ID  which build exactly: the git short hash (hex in upper case, as the unit shows it), "-dirty" when
#             LITEVNA64 or vna_modules hold a change or a new file that is not committed, or "nogit" when git
#             cannot say; then the kind of image (-guide, -noguide, -eraser, -info)
#   GUIDE     1 (the default) or 0: whether the firmware has the Antenna Guide. The kind says which, so the two
#             never have the same name. The eraser and the info image have no guide either way.
# Both can be set in the environment; a BUILD_ID set there must still end in the kind of image being built,
# since lv_flash.py tells the eraser by it, and if it begins with what looks like a git hash, that must be
# the commit checked out, with -dirty when the sources hold changes. The same sources, VERSION and BUILD_ID
# give the same bytes. A build begins by removing the files of the same name, so that none is left from
# an earlier state of the sources when it stops at an error.
# Works in any POSIX shell, Git Bash on Windows included; `make` runs the same script.
set -e
cd "$(dirname "$0")"
VERSION=${VERSION:-V0.2-m0}
CROSS=${CROSS:-arm-none-eabi-}
GUIDE=${GUIDE:-1}
case "$GUIDE" in 0|1) ;; *) echo "compile.sh: GUIDE is '$GUIDE': it takes 0 (no Antenna Guide) or 1" >&2; exit 2 ;; esac
case "${1:-}" in
  "")     NAME=LiteVNA64_DipStick; if [ "$GUIDE" = 1 ]; then KIND=guide; else KIND=noguide; fi ;;   # the firmware
  eraser) KIND=eraser; NAME=LiteVNA64_Eraser ;;
  info)   KIND=info;   NAME=LiteVNA64_Info ;;
  *)      echo "compile.sh: '$1' is not a kind of image (nothing, eraser or info)" >&2; exit 2 ;;
esac
if [ -z "${BUILD_ID:-}" ]; then
  if HASH=$(git -C .. rev-parse --short=7 HEAD 2>/dev/null) && CHANGED=$(git -C .. status --porcelain -- LITEVNA64 vna_modules 2>/dev/null); then
    BUILD_ID=$(printf %s "$HASH" | tr abcdef ABCDEF)
    if [ -n "$CHANGED" ]; then BUILD_ID=$BUILD_ID-dirty; fi
  else
    BUILD_ID=nogit
  fi
  BUILD_ID=$BUILD_ID-$KIND
else
  # Given by hand. Seven hex digits at its start read as a commit: then git, if it can say, must agree
  FIRST=${BUILD_ID%%-*}
  case "$FIRST" in
    [0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f])
      if HASH=$(git -C .. rev-parse --short=7 HEAD 2>/dev/null) && CHANGED=$(git -C .. status --porcelain -- LITEVNA64 vna_modules 2>/dev/null); then
        HASH=$(printf %s "$HASH" | tr abcdef ABCDEF)
        if [ "$(printf %s "$FIRST" | tr abcdef ABCDEF)" != "$HASH" ]; then
          echo "compile.sh: BUILD_ID '$BUILD_ID' names a commit, but the one checked out is $HASH" >&2; exit 2
        fi
        if [ -n "$CHANGED" ]; then
          case "$BUILD_ID" in
            *-dirty-*) ;;
            *) echo "compile.sh: BUILD_ID '$BUILD_ID' must say -dirty: the sources hold changes that are not committed" >&2; exit 2 ;;
          esac
        fi
      fi ;;
  esac
fi
case "$VERSION$BUILD_ID" in *[!A-Za-z0-9._+-]*) echo "compile.sh: VERSION and BUILD_ID take letters, digits and . _ + - only" >&2; exit 2 ;; esac
if [ ${#VERSION} -gt 11 ]; then echo "compile.sh: VERSION '$VERSION' is longer than 11 characters" >&2; exit 2; fi
if [ ${#BUILD_ID} -gt 40 ]; then echo "compile.sh: BUILD_ID '$BUILD_ID' is longer than 40 characters" >&2; exit 2; fi
case "$BUILD_ID" in *-$KIND) ;; *) echo "compile.sh: BUILD_ID '$BUILD_ID' must end in -$KIND, the kind of image being built" >&2; exit 2 ;; esac
OUT=build/$NAME-$VERSION-$BUILD_ID
rm -f "$OUT.bin" "$OUT.bin.sha256" "$OUT.elf" "$OUT.map"
CPU="-mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard"
COMMON="$CPU -O2 -ffunction-sections -fdata-sections -fsingle-precision-constant -Wall -Wextra"
# AetherVNA's files: as its own Makefile builds them
AETHER="$COMMON -ffreestanding -fno-builtin -Werror -DGIT_VERSION=\"dipstick\""
# DipStick's files: as the NanoVNA-F V2 port builds them
DT="$COMMON -fno-strict-aliasing -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable -std=gnu11 \
    -DDT_V2 -DDT_LITEVNA -DDT_HOST_PORT_ARROW -DDT_BUILD=\"$VERSION\" -DDT_BUILD_ID=\"$BUILD_ID\" -I. -I.. -I../vna_modules"
mkdir -p build
LD=link.ld
# With the guide: a guard word in the stack frame of its functions that fill a text buffer (GD_GUARD), and
# every function's stack frame written out (build/*.su) for the report at the end (which needs awk). Neither
# changes the code of a file without the guide, and the build without it is compiled as it always was.
if [ $KIND = guide ]; then DT="$DT -DDT_GUIDE -fstack-protector-explicit -fstack-usage"; AETHER="$AETHER -fstack-usage"; rm -f build/*.su; fi
if [ $KIND = eraser ]; then DT="$DT -DLV_ERASE_ONLY"; fi
if [ $KIND = info ]; then DT="$DT -DLV_INFO_ONLY"; sed "s/LENGTH = 96K/LENGTH = 224K/" link.ld > build/link_info.ld; LD=build/link_info.ld; fi
OBJS=
for f in main gpio usb vna lcd font5x7; do
  ${CROSS}gcc $AETHER -c aether/$f.c -o build/$f.o; OBJS="$OBJS build/$f.o"
done
for f in board console dipstick; do
  ${CROSS}gcc $DT -c $f.c -o build/$f.o; OBJS="$OBJS build/$f.o"
done
for f in dt_screens dt_gfx dt_fonts; do
  ${CROSS}gcc $DT -c ../vna_modules/$f.c -o build/$f.o; OBJS="$OBJS build/$f.o"
done
# The guide's maths (vna_modules/dt_guide_math.c) is a file of its own, which the PC harness
# (tools/sim/gm_test.c, built by tools/sim/check_lv.sh) compiles too. Both sides must get the same
# numbers: single precision only (a double anywhere stops the build), no multiply and add fused
# into one operation on one side and not on the other (-ffp-contract=off), and a square root that
# is the processor's own instruction, not a call into the C library (-fno-math-errno: nothing here
# reads errno).
if [ $KIND = guide ]; then
  ${CROSS}gcc $DT -Werror -Wdouble-promotion -Wfloat-conversion -ffp-contract=off -fno-math-errno -c ../vna_modules/dt_guide_math.c -o build/dt_guide_math.o
  OBJS="$OBJS build/dt_guide_math.o"
fi
${CROSS}gcc $CPU -T $LD -nostartfiles -Wl,--gc-sections -Wl,-Map=$OUT.map -specs=nano.specs -specs=nosys.specs -o $OUT.elf $OBJS -lm
${CROSS}objcopy -O binary $OUT.elf $OUT.bin
${CROSS}size $OUT.elf
# What link.ld guards (plan, section 3, rule 10): the code that was there before the guide ends below
# 0x08020000, and the guide's code and tables come after it. The tables hold the text of the screens.
# The guide's short texts (headings, rows and their notes) are string constants, which cannot be
# placed so: they lie with the other strings of dipstick.o and dt_screens.o.
SYMS=$(${CROSS}nm $OUT.elf)
sym() { v=$(printf '%s\n' "$SYMS" | sed -n "s/^\([0-9a-fA-F]*\) . $1\$/\1/p"); echo $((0x${v:-0})); }
CODE_END=$(sym _existing_code_end)
echo "code before the guide ends at $(printf 0x%08X $CODE_END): $((0x08020000 - CODE_END)) bytes below 0x08020000"
if [ $KIND = guide ]; then
  echo "guide: $(($(sym _guide_code_end) - CODE_END)) bytes of code after that, $(($(sym _guide_tables_end) - $(sym _guide_tables))) bytes of tables and screen texts after the other tables; its short texts are among the other strings"
  # The maths: what its object holds, and how much of that the linker kept (it drops what nothing
  # calls, and until the guide's flow calls the maths that is all of it). It may ask for nothing
  # from outside itself: a function it asked for would be one of the maths library's, whose
  # answers differ from machine to machine (sqrtf() too, if -fno-math-errno were dropped), or
  # one of the compiler's helpers for double precision, which this processor has no
  # instructions for. Its square roots are the processor's instruction, which rounds as the
  # PC's does.
  MATHS=$(${CROSS}size -A build/dt_guide_math.o | awk '$1 == ".guide_text" { c = $2 } $1 == ".guide_rodata" { t = $2 } $1 ~ /^\.(text|rodata|data|bss)/ { o += $2 } END { printf "%d bytes of code and %d of tables in its object (%d elsewhere)", c, t, o }')
  KEPT=$(printf '%s\n' "$SYMS" | awk '$3 ~ /^gm_/ { n++ } END { printf "%d", n }')
  echo "guide, its maths: $MATHS; $KEPT of its functions and tables are in the image"
  WANTS=$(${CROSS}nm -u build/dt_guide_math.o | awk '{ printf "%s ", $2 }')
  if [ -n "$WANTS" ]; then echo "compile.sh: the guide's maths asks for something from outside itself: $WANTS" >&2; rm -f $OUT.bin; exit 1; fi
  if ${CROSS}objdump -d build/dt_guide_math.o | grep -q -e 'vfma' -e 'vfms' -e 'vfnm'; then
    echo "compile.sh: the guide's maths holds a fused multiply and add (it must be compiled with -ffp-contract=off)" >&2; rm -f $OUT.bin; exit 1
  fi
  if grep -q '^ \.text\.g[dp]_' $OUT.map; then echo "compile.sh: a guide function (gd_... or gp_...) lies among the code from before the guide: it lacks GD_FN" >&2; rm -f $OUT.bin; exit 1; fi
  # The guard word of the guide's stack frames and what is done when one is found changed (plan,
  # section 3, rule 6) must be dipstick.c's own: the C library's handler would call abort(). The
  # map says where each came from; nothing of libssp or of the library's stack_protector may be
  # linked in; and the guide's drawing code must in fact ask for them.
  FROM=$(awk '$NF ~ /\.o\)?$/ { obj = $NF } NF == 2 && ($2 == "__stack_chk_guard" || $2 == "__stack_chk_fail") { printf "%s=%s ", $2, obj }' $OUT.map)
  if [ "$FROM" != "__stack_chk_fail=build/dipstick.o __stack_chk_guard=build/dipstick.o " ]; then
    echo "compile.sh: the stack guard and its handler do not both come from dipstick.o (the map says: ${FROM:-neither is there})" >&2; rm -f $OUT.bin; exit 1
  fi
  if grep -q -e libssp -e stack_protector -e ssp_nonshared $OUT.map; then echo "compile.sh: the map names a stack protector of the C library or libssp" >&2; rm -f $OUT.bin; exit 1; fi
  if ! ${CROSS}nm build/dt_screens.o | grep -q ' U __stack_chk_fail$'; then echo "compile.sh: no function of the guide's screens carries the stack guard (GD_GUARD)" >&2; rm -f $OUT.bin; exit 1; fi
  echo "guide: stack guard and its handler from dipstick.o, nothing from libssp or the C library"
  # Does this image measure? While GUIDE_MEASURES is 0 in guide_port.c (plan, section 7: M1 sets it
  # to 1, at the unit) the compiler leaves out the job, and the image must show it: none of the
  # job's functions is in it, and (stack_bound.awk, which reads who calls whom) nothing of the
  # guide can get, by way of any other function, to one that reads the bridge, tunes a
  # synthesizer or changes flash.
  JOB=$(printf '%s\n' "$SYMS" | awk '{ n = $3; sub(/[.].*$/, "", n) } n ~ /^(gd_poll|gd_poll_pass|gp_start|gp_point|gp_survey|gp_done|gp_flash_erase|gp_flash_write|gp_rec_save|gp_usb_hold|lv_measure_s11_khz)$/ { printf "%s ", n }')
  NEVER=
  if grep -q '^#define GUIDE_MEASURES 0$' guide_port.c; then
    if [ -n "$JOB" ]; then echo "compile.sh: GUIDE_MEASURES is 0 in guide_port.c, yet the image holds $JOB" >&2; rm -f $OUT.bin; exit 1; fi
    NEVER="lv_measure_s11 lv_measure_s11_khz lv_sweep_begin measure_point sweep_once cal_measure tune capture3 lv_flash_erase lv_flash_write"
    echo "guide: measures nothing (GUIDE_MEASURES is 0): no function of its job is in the image"
  else
    echo "guide: MEASURES AND WRITES TO FLASH (GUIDE_MEASURES is not 0 in guide_port.c). In the image: $JOB"
  fi
  # The functions marked to carry the stack guard (GD_GUARD: "static GD_FN GD_GUARD" begins the
  # line). stack_bound.awk holds the image to the list: the compiler drops the guard of a function
  # it folds into its caller.
  GUIDE_SRC="../vna_modules/dt_guide.c ../vna_modules/dt_guide_scr.c guide_port.c"
  GUARDED=$(sed -n 's/^static GD_FN GD_GUARD [^(]*[ *]\([A-Za-z_0-9]*\)(.*$/\1/p' $GUIDE_SRC | tr '\n' ' ')
  if [ "$(grep -h '^[A-Za-z].*GD_GUARD' $GUIDE_SRC | grep -c .)" != "$(echo $GUARDED | wc -w | tr -d ' ')" ] || [ -z "$GUARDED" ]; then
    echo "compile.sh: a use of GD_GUARD in the guide's sources is not written 'static GD_FN GD_GUARD ... name(' at the start of a line" >&2; rm -f $OUT.bin; exit 1
  fi
  # The ten largest stack frames of the guide's code, and the deepest the stack can get with it
  # against the 12 KB that link.ld keeps free: stack_bound.awk says how that is worked out, and
  # what else it holds the image to (HALT_CODE: GD_STOP_CANARY, dipstick.c)
  HALT_CODE=4
  if ! ${CROSS}objdump -d $OUT.elf | awk -v lo=$CODE_END -v hi=$(sym _guide_code_end) -v limit=12288 -v never="$NEVER" -v guarded="$GUARDED" -v halt=$HALT_CODE -f stack_bound.awk build/*.su -; then
    echo "compile.sh: the stack bound does not hold, or cannot be worked out, or the image is not what the guide's rules ask" >&2; rm -f $OUT.bin; exit 1
  fi
fi
if command -v sha256sum >/dev/null 2>&1; then SUM=$(sha256sum $OUT.bin); else SUM=$(shasum -a 256 $OUT.bin); fi
SUM=${SUM%% *}
if [ ${#SUM} -ne 64 ]; then echo "compile.sh: no SHA-256 of $OUT.bin (sha256sum or shasum is needed)" >&2; exit 1; fi
printf '%s *%s\n' "$SUM" "${OUT#build/}.bin" > $OUT.bin.sha256
echo "$OUT.bin: $(($(wc -c < $OUT.bin))) bytes, $VERSION $BUILD_ID"

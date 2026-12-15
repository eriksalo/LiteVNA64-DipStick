#!/bin/sh
# DipStick for the LiteVNA 64. Needs only arm-none-eabi-gcc (set CROSS to its prefix if it is not on the PATH).
#   sh compile.sh          ->  build/LiteVNA64_DipStick-$VERSION-$BUILD_ID.bin
#   sh compile.sh info     ->  build/LiteVNA64_Info-$VERSION-$BUILD_ID.bin: writes nothing; shows option bytes and bootloader facts (stack at 224 KB)
#   sh compile.sh eraser   ->  build/LiteVNA64_Eraser-$VERSION-$BUILD_ID.bin: only clears DipStick's saved data (before going back to stock)
# Beside each image goes <name>.bin.sha256. `python lv_flash.py check --file <name>.bin` says what a file is.
#   VERSION   the milestone, shown on the About screen: 11 characters at most
#   BUILD_ID  which build exactly: the git short hash (hex in upper case, as the unit shows it), "-dirty" when
#             LITEVNA64 or vna_modules hold a change or a new file that is not committed, or "nogit" when git
#             cannot say; then the kind of image (-fw, -eraser, -info)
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
case "${1:-}" in
  "")     KIND=fw;     NAME=LiteVNA64_DipStick ;;   # the normal firmware; a later guide switch chooses its kind here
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
${CROSS}gcc $CPU -T $LD -nostartfiles -Wl,--gc-sections -Wl,-Map=$OUT.map -specs=nano.specs -specs=nosys.specs -o $OUT.elf $OBJS -lm
${CROSS}objcopy -O binary $OUT.elf $OUT.bin
${CROSS}size $OUT.elf
if command -v sha256sum >/dev/null 2>&1; then SUM=$(sha256sum $OUT.bin); else SUM=$(shasum -a 256 $OUT.bin); fi
SUM=${SUM%% *}
if [ ${#SUM} -ne 64 ]; then echo "compile.sh: no SHA-256 of $OUT.bin (sha256sum or shasum is needed)" >&2; exit 1; fi
printf '%s *%s\n' "$SUM" "${OUT#build/}.bin" > $OUT.bin.sha256
echo "$OUT.bin: $(($(wc -c < $OUT.bin))) bytes, $VERSION $BUILD_ID"

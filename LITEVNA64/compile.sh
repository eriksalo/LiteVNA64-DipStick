#!/bin/sh
# DipStick for the LiteVNA 64. Needs only arm-none-eabi-gcc (set CROSS to its prefix if it is not on the PATH).
#   sh compile.sh   ->  build/LiteVNA64_DipStick-$VERSION.bin
# Works in any POSIX shell, Git Bash on Windows included; `make` runs the same script.
set -e
cd "$(dirname "$0")"
VERSION=V0.1
CROSS=${CROSS:-arm-none-eabi-}
OUT=build/LiteVNA64_DipStick-$VERSION
CPU="-mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard"
COMMON="$CPU -O2 -ffunction-sections -fdata-sections -fsingle-precision-constant -Wall -Wextra"
# AetherVNA's files: as its own Makefile builds them
AETHER="$COMMON -ffreestanding -fno-builtin -Werror -DGIT_VERSION=\"dipstick\""
# DipStick's files: as the NanoVNA-F V2 port builds them
DT="$COMMON -fno-strict-aliasing -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable -std=gnu11 \
    -DDT_V2 -DDT_LITEVNA -DDT_HOST_PORT_ARROW -DDT_BUILD=\"$VERSION\" -I. -I.. -I../vna_modules"
mkdir -p build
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
${CROSS}gcc $CPU -T link.ld -nostartfiles -Wl,--gc-sections -Wl,-Map=$OUT.map -specs=nano.specs -specs=nosys.specs -o $OUT.elf $OBJS -lm
${CROSS}objcopy -O binary $OUT.elf $OUT.bin
${CROSS}size $OUT.elf

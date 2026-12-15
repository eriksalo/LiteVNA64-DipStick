#!/usr/bin/env bash
# DipStick for the LiteVNA 64: LITEVNA64/stack_bound.awk on made-up images.
#
# compile.sh uses that script to say how deep the stack of the firmware with the
# Antenna Guide can get, and stops the build on its word. Here it is given small
# images written by hand, as the compiler's stack figures (.su) and a
# disassembly, whose answer is known, and each thing it must refuse. No ARM
# compiler is needed. check_lv.sh runs this; by itself:
#   bash tools/sim/check_stack_bound.sh
# The last line is ALL PASSED or FAILED, and the exit code says the same.
#
# GPL v3 or later, same as NanoVNA-D.
set -u
cd "$(dirname "$0")" || exit 1
AWK=${AWK:-awk}
SCRIPT=../../LITEVNA64/stack_bound.awk
T=out_lv/stack_bound
mkdir -p "$T" || exit 1
LO=$((0x08005000))    # where the made-up guide's code begins
HI=$((0x08006000))    # ... and ends

fails=0
expect() { if [ "$2" = yes ]; then echo "  ok   $1"; else echo "  FAIL $1"; fails=$((fails + 1)); fi; }

# One function of the disassembly, and one instruction of it, as objdump -d writes them
fn()  { printf '\n%08x <%s>:\n' "$1" "$2"; pc=$1; }
ins() { printf ' %x:\t0000      \t%s\t%s\n' "$pc" "$1" "${2:-}"; pc=$((pc + 2)); }
su()  { printf '%s:1:1:%s\t%s\t%s\n' "${SU_FILE:-made_up.c}" "$1" "$2" "${3:-static}"; }

# What a case adds to the image: nothing, unless it says so
plain() {
  more_main() { :; }; more_old_b() { :; }; more_lib() { :; }; more_entry() { :; }; more_draw() { :; }; more_fns() { :; }; more_su() { :; }
  DRAW_KIND=static; DRAW_BYTES=200; RESET=reset_handler
}
image() {
  {
    su main 32; su old_a 100; su old_b 40
    su g_entry 24; su g_draw "$DRAW_BYTES" "$DRAW_KIND"; su g_leaf.constprop 16     # (the compiler's name for g_leaf.constprop.0)
    su table 4000                                                                   # not a function: it lies after the code
    more_su
  } > "$T/image.su"
  {
    printf '\nimage.elf:     file format elf32-littlearm\n\n\nDisassembly of section .text:\n'
    fn $((0x08004000)) "$RESET"; ins bl "8004010 <main>"; ins b.n "8004002 <$RESET+0x2>"
    fn $((0x08004010)) main; ins push "{r4, lr}"; ins bl "8004020 <old_a>"; ins bl "8005000 <g_entry>"; more_main; ins b.n "8004012 <main+0x2>"
    fn $((0x08004020)) old_a; ins bl "8004040 <old_b>"; ins bl "8004060 <lib_fn>"; ins bx lr
    fn $((0x08004040)) old_b; ins cmp "r0, #0"; ins bne.n "8004042 <old_b+0x2>"; more_old_b; ins bx lr
    # Two functions of a library: no figures from the compiler, so their pushes are added up (12 + 16 + 20, and 16 + 64)
    fn $((0x08004060)) lib_fn; ins push "{r4, r5, lr}"; ins vpush "{d8-d9}"; ins sub "sp, #20"; more_lib; ins bl "8004080 <lib_two>"; ins bx lr
    fn $((0x08004080)) lib_two; ins stmdb "sp!, {r4, r5, r6, lr}"; ins sub.w "sp, sp, #64	; 0x40"; ins bx lr
    fn $((0x080040a0)) lv_flash_write; ins bx lr
    fn $((0x080040b0)) idle; ins b.n "80040b0 <idle>"                               # a loop, not a call of itself
    more_fns
    # The guide
    fn $LO g_entry; ins push "{r4, lr}"; ins bl "8005020 <g_draw>"; more_entry; ins b.w "8005040 <g_leaf.constprop.0>"
    fn $((0x08005020)) g_draw; ins bl "8004020 <old_a>"; ins bne.n "8005028 <g_draw+0x8>"; more_draw; ins bx lr
    fn $((0x08005040)) g_leaf.constprop.0; ins bx lr
    # After the code: a table, which objdump writes out as if it were instructions
    fn $HI table; ins bl "8006000 <table>"; ins push "{r0, r1, r2, r3, r4, r5, r6, r7, lr}"; ins blx r7
  } > "$T/image.dis"
}
# bound LIMIT [NEVER [GUARDED [HALT]]]: the script's output in $out, its exit code in $rc
bound() {
  image
  out=$("$AWK" -v lo="$LO" -v hi="$HI" -v limit="$1" -v never="${2:-}" -v guarded="${3:-}" -v halt="${4:-}" -f "$SCRIPT" "$T/image.su" - < "$T/image.dis" 2>&1); rc=$?
}
has() { case "$out" in *"$1"*) echo yes ;; *) echo no ;; esac; }
is()  { if [ "$1" = "$2" ]; then echo yes; else echo no; fi; }
refused() { if [ "$rc" -ne 0 ] && [ "$(has "$1")" = yes ]; then echo yes; else echo no; fi; }

echo "1. An image whose answer is known"
plain; bound 12288
echo "$out" | sed 's/^/       /'
expect "it is accepted" "$(is "$rc" 0)"
expect "the guide's frames, largest first, by the compiler's figures (also for a name it wrote without the .0)" "$(has 'of its 3 functions: g_draw 200, g_entry 24, g_leaf.constprop.0 16 bytes')"
expect "the deepest chain without the guide: 260 bytes, the library's two frames added up from their pushes" "$(has 'without the guide is 260 bytes: reset_handler 0 > main 32 > old_a 100 > lib_fn 48 > lib_two 80')"
expect "the deepest chain that begins in the guide: 452 bytes" "$(has 'begins in the guide is 452 bytes: g_entry 24 > g_draw 200 > old_a 100 > lib_fn 48 > lib_two 80')"
expect "the two together against the reserve, and the deepest chain the image really holds: 484 bytes" "$(has '260 + 452 = 712 bytes of the 12288 kept for the stack, 11576 to spare (the deepest chain the image holds from the reset handler: 484 bytes; 3 frames added up')"
expect "a branch inside a function, a loop on its own first instruction and the table after the code are no calls" "$(case "$out" in *"can call itself"*|*"through a pointer"*|*table*) echo no ;; *) echo yes ;; esac)"

echo "2. The reserve"
plain; bound 712
expect "a reserve of exactly what is needed is accepted" "$(is "$rc" 0)"
plain; bound 711
expect "one byte less is refused" "$(refused 'that does not fit')"
plain; DRAW_BYTES=11777; bound 12288
expect "a frame of the guide that is 1 byte too large for 12288 is refused" "$(refused 'that does not fit')"
plain; DRAW_BYTES=11776; bound 12288
expect "and the largest that fits is not" "$(is "$rc" 0)"

echo "3. What has no bound"
plain; more_draw() { ins bl "8005020 <g_draw>"; }; bound 12288
expect "a function that calls itself" "$(refused 'g_draw() can call itself')"
plain; more_old_b() { ins bl "8004020 <old_a>"; }; bound 12288
expect "two functions that call each other" "$(refused 'can call itself')"
plain; DRAW_KIND=dynamic; bound 12288
expect "a frame the compiler gave no fixed size" "$(refused 'the frame of g_draw() has no fixed size')"
plain; more_lib() { ins sub "sp, r3"; }; bound 12288
expect "a library function that moves the stack by an amount that is not a number" "$(refused 'lib_fn() moves the stack by an amount that is not a number')"
plain; RESET=start_here; bound 12288
expect "an image without a reset handler" "$(refused 'no reset_handler in the image')"

echo "4. Calls through a pointer"
plain; more_draw() { ins blx r3; }; bound 12288
expect "one in a function the script has not been told about is refused" "$(refused 'g_draw() calls through a pointer')"
plain; more_main() { ins bl "80040c0 <dt_gfx_render>"; }
more_fns() { fn $((0x080040c0)) dt_gfx_render; ins blx r3; ins bx lr; fn $((0x080040e0)) dt_flush; ins bx lr; }
more_su() { su dt_gfx_render 300; su dt_flush 500; }
bound 12288
expect "the one in dt_gfx_render() counts as a call of dt_flush(): 32 + 300 + 500" "$([ "$rc" -eq 0 ] && has 'without the guide is 832 bytes: reset_handler 0 > main 32 > dt_gfx_render 300 > dt_flush 500')"
more_fns() { fn $((0x080040c0)) dt_gfx_render; ins blx r3; ins bx lr; }
bound 12288
expect "and is refused when dt_flush() is not in the image" "$(refused 'dt_flush(), which dt_gfx_render() is said to call, is not in the image')"
plain; more_fns() { fn $((0x080040c0)) lcd_window; ins blx r6; ins bx lr; }; bound 12288
expect "the one in lcd_window() reaches nothing while nothing can set the capture sink" "$(is "$rc" 0)"
plain; more_fns() { fn $((0x080040c0)) lcd_window; ins blx r6; ins bx lr; fn $((0x080040e0)) lcd_capture_sink; ins bx lr; }; bound 12288
expect "and is refused once lcd_capture_sink() is in the image" "$(refused 'lcd_capture_sink() is in the image')"

echo "5. What the guide may not get to in a build that measures nothing"
plain; more_entry() { ins bl "80040a0 <lv_flash_write>"; }; bound 12288 "lv_flash_erase lv_flash_write"
expect "a guide function that calls lv_flash_write() is refused" "$(refused 'the guide can get to lv_flash_write(): g_entry() > lv_flash_write()')"
plain; more_entry() { ins bl "80040a0 <lv_flash_write>"; }; bound 12288
expect "not in a build that may (no list given)" "$(is "$rc" 0)"
plain; more_old_b() { ins bl "80040a0 <lv_flash_write>"; }; bound 12288 "lv_flash_erase lv_flash_write"
expect "one that gets to it by way of two functions of the other code is refused, and the way is said" "$(refused 'g_draw() > old_a() > old_b() > lv_flash_write()')"
plain; more_main() { ins bl "80040a0 <lv_flash_write>"; }; bound 12288 "lv_flash_erase lv_flash_write"
expect "the other code may call it where the guide cannot get to that call" "$(is "$rc" 0)"
plain; more_draw() { ins bl "80040c0 <tune.constprop.0>"; }; more_fns() { fn $((0x080040c0)) tune.constprop.0; ins bx lr; }; bound 12288 "tune"
expect "a copy of a function that the compiler made under another name (tune.constprop.0) counts as that function" "$(refused 'the guide can get to tune(): ')"
plain; more_draw() { ins bl "80040c0 <tuner>"; }; more_fns() { fn $((0x080040c0)) tuner; ins bx lr; }; bound 12288 "tune"
expect "and a function whose name only begins the same does not" "$(is "$rc" 0)"

echo "6. Where the functions of the guide's own source files lie"
plain; more_su() { SU_FILE=../vna_modules/dt_guide_scr.c su g_stray 16; }; more_fns() { fn $((0x080040c0)) g_stray; ins bx lr; }; bound 12288
expect "one that lies among the other code is refused" "$(refused 'g_stray() of dt_guide_scr.c lies outside the guide')"
plain; more_su() { SU_FILE=guide_port.c su g_stray 16; }; more_fns() { fn $((0x080040c0)) g_stray.part.0; ins bx lr; }; bound 12288
expect "also a part of one that the compiler split off (g_stray.part.0), from guide_port.c" "$(refused 'g_stray.part.0() of guide_port.c lies outside the guide')"
plain; more_su() { SU_FILE=../vna_modules/dt_guide_scr.c su g_leaf 16; SU_FILE=guide_port.c su g_entry 24; }; bound 12288
expect "the ones that lie in the guide's code are accepted" "$(is "$rc" 0)"
plain; more_su() { SU_FILE=../vna_modules/dt_ui.c su g_stray 16; }; more_fns() { fn $((0x080040c0)) g_stray; ins bx lr; }; bound 12288
expect "and a function of another file may lie among the other code" "$(is "$rc" 0)"

# The guard's handler as compile.sh wants it, and one guarded function
handler() { fn $((0x080040c0)) __stack_chk_fail; ins push "{r3, lr}"; ins movs "r0, #4"; ins bl "80040e0 <gp_halt>"; fn $((0x080040e0)) gp_halt; ins b.n "80040e0 <gp_halt>"; }
echo "7. The stack guard of the functions marked for it"
plain; more_fns() { handler; }; more_draw() { ins bl "80040c0 <__stack_chk_fail>"; }; bound 12288 "" "g_draw"
expect "a marked function with the guard in it is accepted" "$([ "$rc" -eq 0 ] && has 'guide: 1 functions marked GD_GUARD, each in the image with its stack guard')"
plain; more_fns() { handler; }; bound 12288 "" "g_draw"
expect "a marked function without it is refused" "$(refused 'g_draw() is marked GD_GUARD, yet has no stack guard in the image')"
plain; more_fns() { handler; }; more_draw() { ins bl "80040c0 <__stack_chk_fail>"; }; bound 12288 "" "g_draw g_folded"
expect "a marked function that is not in the image (folded into its caller) is refused" "$(refused 'g_folded() is marked GD_GUARD, yet is not a function of its own in the image')"
plain; more_fns() { handler; }; more_draw() { ins bl "80040c0 <__stack_chk_fail>"; }; more_entry() { ins bl "80040c0 <__stack_chk_fail>"; }; bound 12288 "" "g_draw"
expect "a function with a guard that is not marked is refused" "$(refused 'g_entry() has a stack guard and is not among the functions marked GD_GUARD')"
plain; more_fns() { handler; fn $((0x08005060)) g_draw.constprop.0; ins bx lr; }; more_draw() { ins bl "80040c0 <__stack_chk_fail>"; }; bound 12288 "" "g_draw"
expect "a copy of a marked function (g_draw.constprop.0) without the guard is refused" "$(refused 'g_draw.constprop.0() is marked GD_GUARD, yet has no stack guard')"
plain; more_fns() { handler; }; more_draw() { ins bl "80040c0 <__stack_chk_fail>"; }; bound 12288
expect "with no list given, nothing is asked" "$(is "$rc" 0)"

echo "8. What is done when a guard is found changed"
plain; more_fns() { handler; }; bound 12288 "" "" 4
expect "push, the code 4 and the call of gp_halt() are accepted" "$(is "$rc" 0)"
plain; more_fns() { fn $((0x080040c0)) __stack_chk_fail; ins movs "r0, #4"; ins b.w "80040e0 <gp_halt>"; fn $((0x080040e0)) gp_halt; ins b.n "80040e0 <gp_halt>"; }; bound 12288 "" "" 4
expect "also as a plain branch to it, with nothing pushed" "$(is "$rc" 0)"
plain; more_fns() { handler; }; bound 12288 "" "" 5
expect "another code than the one asked for is refused" "$(refused '__stack_chk_fail() is not gp_halt(5) and nothing else. In the image: push {r3, lr}; movs r0, #4; bl 80040e0 <gp_halt>')"
plain; more_fns() { fn $((0x080040c0)) __stack_chk_fail; ins push "{r3, lr}"; ins bl "8004020 <old_a>"; ins movs "r0, #4"; ins bl "80040e0 <gp_halt>"; fn $((0x080040e0)) gp_halt; ins b.n "80040e0 <gp_halt>"; }; bound 12288 "" "" 4
expect "a handler that does something else first is refused" "$(refused '__stack_chk_fail() is not gp_halt(4) and nothing else')"
plain; more_fns() { fn $((0x080040c0)) __stack_chk_fail; ins push "{r3, lr}"; ins movs "r0, #4"; ins bl "80040e0 <gp_halt>"; ins bx lr; fn $((0x080040e0)) gp_halt; ins b.n "80040e0 <gp_halt>"; }; bound 12288 "" "" 4
expect "one that has anything after the call is refused" "$(refused '__stack_chk_fail() is not gp_halt(4) and nothing else')"
plain; more_fns() { fn $((0x080040c0)) __stack_chk_fail; ins push "{r3, lr}"; ins bl "80040e0 <gp_halt.constprop.0>"; fn $((0x080040e0)) gp_halt.constprop.0; ins b.n "80040e0 <gp_halt.constprop.0>"; }; bound 12288 "" "" 4
expect "one that calls a copy of gp_halt() with the code built in, which cannot be read here, is refused" "$(refused '__stack_chk_fail() is not gp_halt(4) and nothing else')"
plain; more_fns() { fn $((0x080040c0)) __stack_chk_fail; ins push "{r3, lr}"; ins movs "r0, #4"; ins bl "80040e0 <abort>"; fn $((0x080040e0)) abort; ins b.n "80040e0 <abort>"; }; bound 12288 "" "" 4
expect "one that calls something else is refused" "$(refused '__stack_chk_fail() is not gp_halt(4) and nothing else')"
plain; bound 12288 "" "" 4
expect "an image without the handler is refused" "$(refused 'In the image: not there')"

echo "9. A stack frame added up from the instructions: stores that move the stack pointer"
plain; more_lib() { ins str.w "lr, [sp, #-4]!"; ins strd "r4, r5, [sp, #-16]!"; ins ldr.w "lr, [sp], #4"; ins str "r0, [sp, #8]"; }; bound 12288
expect "'str lr, [sp, #-4]!' and 'strd r4, r5, [sp, #-16]!' add 4 and 16 bytes; a load that moves it up, and a plain store, add nothing" "$([ "$rc" -eq 0 ] && has 'without the guide is 280 bytes: reset_handler 0 > main 32 > old_a 100 > lib_fn 68 > lib_two 80')"
plain; more_lib() { ins str "r0, [sp], #-8"; }; bound 12288
expect "'str r0, [sp], #-8' adds 8" "$([ "$rc" -eq 0 ] && has 'lib_fn 56 > lib_two 80')"
plain; more_lib() { ins str "r0, [sp, r3]!"; }; bound 12288
expect "a store that moves it by an amount that is not a number is refused" "$(refused 'lib_fn() moves the stack by an amount that is not a number')"

if [ "$fails" -eq 0 ]; then echo; echo "ALL PASSED: 0 failure(s)"; exit 0; fi
echo; echo "FAILED: $fails failure(s)"
exit 1

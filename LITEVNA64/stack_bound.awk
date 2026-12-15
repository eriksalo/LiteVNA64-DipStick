# DipStick for the LiteVNA 64: how deep can the stack get? Used by compile.sh
# for the build with the Antenna Guide (plan, section 3, rule 10).
#
#   awk -v lo=A -v hi=B -v limit=N [-v never="f g"] [-v guarded="f g"] [-v halt=N] \
#       -f stack_bound.awk build/*.su - < disassembly
#
# lo and hi (decimal) are where the guide's code begins and ends in the image,
# and limit is the stack reserve in bytes. The .su files are the compiler's own
# figures for the stack frame of every function it compiled (-fstack-usage);
# the disassembly is `objdump -d` of the linked image.
#
# What else it holds the image to, each only when asked:
#  - never names functions that nothing of the guide may get to (compile.sh:
#    the ones that measure, switch the signal on and change flash, in a build
#    that is to do none of it): not by calling one, and not by way of any other
#    function, the old code's included. The clones the compiler makes of a
#    function (name.constprop.0 and the like) count as that function;
#  - guarded names the guide's functions that are marked to carry the stack
#    guard: each must be in the image as a function of its own, with the call
#    of __stack_chk_fail in it, and no other function may have one;
#  - halt is the code __stack_chk_fail() must stop with: the function must be,
#    in the image, a call of gp_halt() with that number and nothing else.
# And always: a function whose source file is one of the guide's (dt_guide*,
# guide_port.c) must lie between lo and hi.
#
# How the bound is made:
#  - a frame is the compiler's figure. A function it did not compile (the C
#    and maths libraries, start-up code) gets every push and every "sub sp" in
#    its body added up, and every store that moves the stack pointer down
#    ("[sp, #-8]!"), which is its frame or more;
#  - who calls whom is read from the image itself: every bl, and every branch
#    that leaves its function, counts as a call. So what the compiler folded
#    into its caller is counted once, in the caller's frame;
#  - a call through a pointer cannot be read that way. There are three, and
#    they are named in ptr_calls below with what they can reach; any other
#    stops the build;
#  - a function that calls itself, directly or by way of others, or whose
#    frame the compiler could not give a size, stops the build too;
#  - two functions of the same name in different files count as one, with the
#    larger frame and the calls of both;
#  - there are no interrupts in this firmware (aether/main.c), so nothing is
#    added for one.
# The answer is the deepest chain of the code without the guide, from the reset
# handler, plus the deepest chain that begins in any guide function: more than
# any real chain, since the guide is not entered from the deepest point of the
# other code. It is worked out from the image, not measured on a unit.
#
# GPL v3 or later, same as NanoVNA-D.

function hex(s,   i, c, v) {
  v = 0; s = tolower(s)
  for (i = 1; i <= length(s); i++) { c = index("0123456789abcdef", substr(s, i, 1)); if (!c) break; v = v * 16 + c - 1 }
  return v
}
function frame_of(f,   g) {
  if (f in frame) return frame[f]
  g = f; sub(/\.[0-9]+$/, "", g)
  if (g in frame) return frame[g]
  guessed[f] = 1
  return (f in est) ? est[f] : 0
}
# The deepest chain from f. mode 1: without the guide's functions
function depth(f, mode,   i, n, c, d, best, kids) {
  if ((mode, f) in memo) return memo[mode, f]
  if ((mode, f) in busy) { if (!(f in loops)) { loops[f] = 1; n_loops++ } return 0 }
  busy[mode, f] = 1
  best = 0
  n = split(calls[f], kids, " ")
  for (i = 1; i <= n; i++) {
    c = kids[i]
    if (!(c in addr)) continue
    if (mode == 1 && addr[c] >= lo && addr[c] < hi) continue
    d = depth(c, mode)
    if (d > best) { best = d; next_of[mode, f] = c }
  }
  delete busy[mode, f]
  memo[mode, f] = frame_of(f) + best
  return memo[mode, f]
}
function chain(f, mode,   s, n) {
  s = ""
  for (n = 0; f != "" && n < 60; n++) {
    s = s (n ? " > " : "") f " " frame_of(f)
    f = ((mode, f) in next_of) ? next_of[mode, f] : ""
  }
  return s
}
function call(to) { if (to != cur && index(" " calls[cur] " ", " " to " ") == 0) calls[cur] = calls[cur] " " to }
function base(f) { sub(/\..*$/, "", f); return f }
# Everything that can be got to from f: via[] says from where
function reach(f, from,   i, n, kids) {
  if (f in via) return
  via[f] = from
  n = split(calls[f], kids, " ")
  for (i = 1; i <= n; i++) if (kids[i] in addr) reach(kids[i], f)
}
function way_to(f,   s, n) {
  s = f "()"
  for (n = 0; via[f] != "" && n < 60; n++) { f = via[f]; s = f "() > " s }
  return s
}

BEGIN {
  FS = "\t"
  # Calls through a pointer: the function they are in, and what they can reach.
  # dt_gfx_render() is given dt_flush() by dt_ui.c, its one caller. The two in aether/lcd.c call
  # the capture sink, which nothing sets: lcd_capture_sink() is not in the image (checked below).
  ptr_calls["dt_gfx_render"] = "dt_flush"
  ptr_calls["lcd_window"] = ""
  ptr_calls["cap_flush"] = ""
}

# A .su file: file:line:column:function <tab> bytes <tab> static | dynamic | dynamic,bounded
FILENAME ~ /\.su$/ {
  name = $1; sub(/^.*:/, "", name)
  if (!(name in frame) || $2 + 0 > frame[name]) frame[name] = $2 + 0
  if ($3 != "static") dynamic[name] = 1
  src = $1; sub(/:[0-9]+:[0-9]+:[^:]*$/, "", src); sub(/^.*[\/\\]/, "", src)
  if (src ~ /^(dt_guide[a-z0-9_]*\.[ch]|guide_[a-z0-9_]*\.[ch])$/) guide_src[base(name)] = src
  n_su++
  next
}

# The disassembly
/^[0-9a-f]+ <[^>]+>:$/ {
  split($0, w, " ")
  cur = w[2]; sub(/^</, "", cur); sub(/>:$/, "", cur)
  a = hex(w[1])
  if (!(cur in addr)) { addr[cur] = a; n_fn++ }
  code = a < hi                           # after the guide's code come the tables: not instructions
  next
}
/^ +[0-9a-f]+:\t/ && code {
  op = $3; arg = $4; sub(/ *;.*$/, "", arg)
  if (cur == "__stack_chk_fail" && op != "nop") handler = handler (handler == "" ? "" : "; ") op " " arg
  if (op == "blx" || op ~ /^bl?(eq|ne|cs|cc|hs|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le)?(\.n|\.w)?$/ || op ~ /^cbn?z$/) {
    if (match(arg, /<[^>+]+/)) {
      to = substr(arg, RSTART + 1, RLENGTH - 1)
      if (to == cur && (op == "bl" || op == "blx")) { if (!(cur in loops)) { loops[cur] = 1; n_loops++ } }   # it calls itself
      else call(to)                         # (a plain branch to itself is a loop, and adds nothing)
      if (to == "__stack_chk_fail") checks[cur] = 1
    }
    else if ((op == "blx" || op == "bx") && arg != "lr") pointer[cur]++
  } else if (op == "bx" && arg != "lr") pointer[cur]++
  else if (op == "push" || op ~ /^stmdb/) { if (op == "push" || arg ~ /^sp!/) { sub(/^[^{]*/, "", arg); est[cur] += 4 * split(arg, w, ",") } }
  else if (op == "vpush") {
    if (match(arg, /[ds][0-9]+-[ds][0-9]+/)) { split(substr(arg, RSTART + 1, RLENGTH - 1), w, /-[ds]/); n = w[2] - w[1] + 1 } else n = 1
    est[cur] += n * (arg ~ /d/ ? 8 : 4)
  } else if (op ~ /^subw?(\.w)?$/ && arg ~ /^sp, /) {
    if (match(arg, /#[0-9]+$/)) est[cur] += substr(arg, RSTART + 1) + 0
    else odd[cur] = 1                     # the stack moved by an amount that is not a number
  } else if (arg ~ /\[sp[^]]*\]!/ || arg ~ /\[sp\], /) {   # a load or store that moves the stack pointer as well
    if (match(arg, /\[sp, #-[0-9]+\]!/)) est[cur] += substr(arg, RSTART + 7, RLENGTH - 9) + 0      # str r4, [sp, #-8]!
    else if (match(arg, /\[sp\], #-[0-9]+$/)) est[cur] += substr(arg, RSTART + 8) + 0              # str r4, [sp], #-8
    else if (arg !~ /\[sp, #[0-9]+\]!/ && arg !~ /\[sp\], #[0-9]+$/) odd[cur] = 1                # (up: a pop by another name)
  }
  next
}

END {
  bad = 0
  if (!n_su || !n_fn) { print "stack_bound.awk: no stack figures or no disassembly to read"; exit 1 }
  if (!("reset_handler" in addr)) { print "stack_bound.awk: no reset_handler in the image"; exit 1 }
  if ("lcd_capture_sink" in addr) { print "stack_bound.awk: lcd_capture_sink() is in the image: what the capture sink can call is no longer nothing"; bad = 1 }
  for (f in pointer) {
    if (!(f in ptr_calls)) { print "stack_bound.awk: " f "() calls through a pointer: say in ptr_calls what it can reach"; bad = 1; continue }
    n = split(ptr_calls[f], w, " ")
    for (i = 1; i <= n; i++) {
      if (!(w[i] in addr)) { print "stack_bound.awk: " w[i] "(), which " f "() is said to call, is not in the image"; bad = 1 }
      cur = f; call(w[i])
    }
  }
  for (f in dynamic) if (f in addr) { print "stack_bound.awk: the frame of " f "() has no fixed size"; bad = 1 }
  for (f in odd) { print "stack_bound.awk: " f "() moves the stack by an amount that is not a number"; bad = 1 }

  # The ten largest frames of the guide's code
  n_guide = 0
  for (f in addr) if (addr[f] >= lo && addr[f] < hi) { n_guide++; list[n_guide] = f }
  if (!n_guide) { print "stack_bound.awk: no guide function between the addresses given"; exit 1 }
  # What nothing of the guide may get to
  n_never = split(never, w, " ")
  if (n_never) {
    for (i = 1; i <= n_never; i++) is_never[w[i]] = 1
    for (i = 1; i <= n_guide; i++) reach(list[i], "")
    for (f in via) if (base(f) in is_never) { print "stack_bound.awk: the guide can get to " base(f) "(): " way_to(f); bad = 1 }
  }
  # The guide's own source files, and where their functions lie
  for (f in addr) if ((base(f) in guide_src) && (addr[f] < lo || addr[f] >= hi)) {
    print "stack_bound.awk: " f "() of " guide_src[base(f)] " lies outside the guide's code: it lacks GD_FN"; bad = 1
  }
  # The stack guard: in every function marked for it, and in no other
  n_guarded = split(guarded, w, " ")
  if (n_guarded) {
    for (i = 1; i <= n_guarded; i++) { is_guarded[w[i]] = 1; n_found[w[i]] = 0 }
    for (f in addr) if (base(f) in is_guarded) {
      n_found[base(f)]++
      if (!(f in checks)) { print "stack_bound.awk: " f "() is marked GD_GUARD, yet has no stack guard in the image"; bad = 1 }
    }
    for (i = 1; i <= n_guarded; i++) if (!n_found[w[i]]) {
      print "stack_bound.awk: " w[i] "() is marked GD_GUARD, yet is not a function of its own in the image: its buffer lies unguarded in its caller"; bad = 1
    }
    for (f in checks) if (!(base(f) in is_guarded)) { print "stack_bound.awk: " f "() has a stack guard and is not among the functions marked GD_GUARD"; bad = 1 }
    print "guide: " n_guarded " functions marked GD_GUARD, each in the image with its stack guard"
  }
  # What is done when a guard is found changed: gp_halt(halt), and nothing else
  if (halt != "") {
    h = handler; sub(/^push \{[^}]*\}; /, "", h)
    if (!match(h, /; (bl|b|b\.n|b\.w) [0-9a-f]+ <gp_halt>$/) || substr(h, 1, RSTART - 1) != "movs r0, #" halt) {
      print "stack_bound.awk: __stack_chk_fail() is not gp_halt(" halt ") and nothing else. In the image: " (handler == "" ? "not there" : handler); bad = 1
    }
  }
  for (i = 1; i <= n_guide; i++) for (j = i + 1; j <= n_guide; j++)
    if (frame_of(list[j]) > frame_of(list[i]) || (frame_of(list[j]) == frame_of(list[i]) && list[j] < list[i])) { t = list[i]; list[i] = list[j]; list[j] = t }
  printf "guide: the ten largest stack frames of its %d functions:", n_guide
  for (i = 1; i <= 10 && i <= n_guide; i++) printf "%s %s %d", (i > 1 ? "," : ""), list[i], frame_of(list[i])
  printf " bytes\n"

  existing = depth("reset_handler", 1)
  whole = depth("reset_handler", 0)
  guide = 0
  for (i = 1; i <= n_guide; i++) { d = depth(list[i], 0); if (d > guide || (d == guide && list[i] < top)) { guide = d; top = list[i] } }
  for (f in loops) { print "stack_bound.awk: " f "() can call itself: no bound"; bad = 1 }
  n_guess = 0
  for (f in guessed) n_guess++
  print "stack: the deepest chain without the guide is " existing " bytes: " chain("reset_handler", 1)
  print "stack: the deepest chain that begins in the guide is " guide " bytes: " chain(top, 0)
  print "stack: " existing " + " guide " = " existing + guide " bytes of the " limit " kept for the stack, " limit - existing - guide " to spare" \
        " (the deepest chain the image holds from the reset handler: " whole " bytes; " n_guess " frames added up from push and sub instructions)"
  if (existing + guide > limit) { print "stack_bound.awk: that does not fit"; bad = 1 }
  exit bad
}

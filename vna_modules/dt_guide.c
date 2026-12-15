/*
 * Antenna Guide: the flow. Included by dt_ui.c (DT_GUIDE), which gives it the
 * view V_GUIDE; drawn by dt_guide_scr.c. See dt_guide.h.
 *
 * The steps are the table gd_steps[]: for each its texts, its rows and where
 * every row, its key and BACK lead. Every change of step goes through
 * gd_set_step().
 *
 * Nothing here measures. Whatever would measure goes through gd_measure(),
 * which hands a job to the port (LITEVNA64/guide_port.c) when the port says
 * that it measures, and otherwise leads to "Not in this build yet". "What is
 * this antenna" is whole; of "Tune an antenna" only the screens are there, and
 * a build that measures says so at its first step.
 * Steps that show a measured figure are entered only with a measurement in
 * G.d: a job puts one there, and so does the simulator's test entry
 * (DT_GUIDE_TEST, at the end of this file, never built into the firmware).
 *
 * GPL v3 or later, same as NanoVNA-D.
 */
#ifdef DT_GUIDE
#include "dt_guide.h"

static void dt_help_open(void);

// What the port supplies (LITEVNA64/guide_port.c): the measurement job, and what guards it.
// A job is begun on a graph step; it fills G.d as it goes and ends by itself in gd_job_ended()
// or, done, in gd_survey_done() and its like. Those of tuning (FIND, LIVE, AGAIN) are not built.
enum { GD_JOB_SURVEY, GD_JOB_PIN, GD_JOB_CAL, GD_JOB_FIND, GD_JOB_LIVE, GD_JOB_AGAIN, GD_JOB_EMPTY, GD_JOBS };
enum { GD_IN_POLL = 1, GD_IN_CHOOSE, GD_IN_BACK, GD_IN_MOVE, GD_IN_KEY, GD_IN_TOUCH, GD_IN_OPEN, GD_IN_ERASE };   // where the breadcrumb was set
static int  gp_measures(void);          // 0: this build measures nothing
static int  gp_usb_refuses(void);       // rule 8
static int  gp_batt_low(void);          // rule 9
static void gp_start(uint8_t kind);
static int  gp_stop(void);              // a job that is running ends: signal off, averaging automatic. 1: one was
static int  gp_own(int on);             // the guide takes the radio, or gives it back. 1: a job was running
static int  gp_touch_ignored(void);     // the panel read touched for 2 s as the job began: a tap stops nothing
static void gp_crumb(uint8_t where);    // the breadcrumb: set on the way into a handler, cleared (0) on the way out
static uint8_t gp_crumb_found(void);    // the step + 1 the last run stopped in, 0: none
static void gp_judge(void);             // the last survey, the answers and the highlighted dip: where they lead, into G.d
static int  gp_percent(void);           // how far a job without a graph is
static int  gp_cal_begun(void);         // a calibration is being written
static int  gp_cal_save(void);          // ... and is made the one in use. 1: done

//------------------------------------------------------------------------------
// Fixed lines that more than one step shows
//------------------------------------------------------------------------------
#define GD_PIN      "First check: PIN meets HOLE at every joint, screwed fully home."
#define GD_SAFE_1   "!Take the antenna off its radio or router first. Never connect PORT 1 to a radio, a router, a TV socket or anything with power: it destroys the tester."
#define GD_SAFE_2   "!The tester cannot tell if something is powered. It will not warn you."
#define GD_NOT_SAVED "?o?cNot saved. Your earlier guide calibration is still in use.\n?o?CNot saved. No guide calibration yet."
#define GD_OHM75    "?z~SWR here is for 50 ohm. Reference is set to 75."
#define GD_REGION   "%~Band names for: $r. Change in Settings."
#define GD_NO_ADAPT "?e!No adapter was fitted: the pins may not have touched."
#define GD_NUMBERS  "Dip $f, target $t. SWR at the target $S.\n?b^through the cable: the real figure is worse"
#define GD_STOP_NEXT "Press BACK and try once more. If it stops again, photograph this screen."

//------------------------------------------------------------------------------
// Rows
//------------------------------------------------------------------------------
static const gd_row_t gd_r_g0[] GD_RO = {
  {"What is this antenna", "Screw on an antenna you know nothing about. The tester measures it and says what it is tuned for.", GD_TO_IDENTIFY, 0, 0, 0, 0, 0},
  {"Tune an antenna", "Cut or slide an antenna a little at a time, until it is tuned for the frequency you pick.", GD_TO_TUNE, 0, 0, 0, 0, 0},
  {"Calibrate again", "Measure the three kit parts again: when a result says so, or after a big change in temperature.", GD_TO_RECAL, 0, 'c', 0, 0, 0},
  {"Calibrate", "Measure the three kit parts, once. The guide also asks for this by itself before its first measurement.", GD_TO_RECAL, 0, 'C', 0, 0, 0},
  {"Unit check", "Figures about the tester itself, to photograph when something looks wrong.", GD_X_NIY, 0, 0, 0, 0, 0},
  {"How to use", "How the jog and the screen work here, and what SWR means.", GD_TO_HELP, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_i0[] GD_RO = {
  {"I have the three parts", NULL, GD_I1, GD_R_DEFAULT, 0, 0, 0, 0},
  {"I do not have the three parts", NULL, GD_I0B, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_i1[] GD_RO = {
  {"PIN, loose nut", "A pin in the middle and a nut that turns. This fits PORT 1 as it is.", GD_TO_CONN_DONE, 0, 0, GD_SET_ADAPTER, GD_ADAPTER_NONE, GD_PIC_PIN_NUT},
  {"HOLE, loose nut", "A hole in the middle and a nut that turns. Common on WiFi and LoRa antennas. It screws on, but it will not connect.", GD_I1A, 0, 0, 0, 0, GD_PIC_HOLE_NUT},
  {"HOLE, outside thread", "A hole in the middle and a thread on the outside, like PORT 1 itself. It needs a coupler.", GD_I1B, 0, 0, 0, 0, GD_PIC_HOLE_THREAD},
  {"PIN, outside thread", "A pin in the middle and a thread on the outside. It needs a reverse adapter.", GD_I1C, 0, 0, 0, 0, GD_PIC_PIN_THREAD},
  {"Something else", "A bigger plug, a snap-on one, or one you cannot make out.", GD_I1X, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_i1a[] GD_RO = {
  {"I have the adapter", NULL, GD_TO_CONN_DONE, 0, 0, GD_SET_ADAPTER, GD_ADAPTER_ON, 0},
  {"Measure without it", NULL, GD_TO_CONN_DONE, 0, 0, GD_SET_ADAPTER, GD_ADAPTER_LEFT_OFF, 0},
  {"Stop here for now", NULL, GD_TO_HOME, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_adapter[] GD_RO = {
  {"I have the adapter", NULL, GD_TO_CONN_DONE, 0, 0, GD_SET_ADAPTER, GD_ADAPTER_ON, 0},
  {"Stop here for now", NULL, GD_TO_HOME, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_i2[] GD_RO = {
  {"Stick in a plastic cover", "Straight, often with a hinge at the plug. Usual on routers and LoRa boxes.", GD_TO_GATE, 0, 0, GD_SET_SHAPE, 1, 0},
  {"Short rubber stub", "Thick and bendy, a finger long or less. Usual on handheld radios.", GD_TO_GATE, 0, 0, GD_SET_SHAPE, 2, 0},
  {"Bare metal whip", "A thin rod or wire with no cover, or one that pulls out in sections.", GD_TO_GATE, 0, 0, GD_SET_SHAPE, 3, 0},
  {"Coil or spring", "A coil you can see, or the shape of a spring under its cover.", GD_TO_GATE, 0, 0, GD_SET_SHAPE, 4, 0},
  {"Flat blade or paddle", "Flat and wide: a circuit board inside a plastic paddle.", GD_TO_GATE, 0, 0, GD_SET_SHAPE, 5, 0},
  {"Mushroom or dome", "A round cap on a short stem, for a roof or a vehicle.", GD_TO_GATE, 0, 0, GD_SET_SHAPE, 6, 0},
  {"On a cable: small puck or box (GPS)", "A small flat block at the end of a thin cable.", GD_I2A, 0, 0, GD_SET_SHAPE, 7, 0},
  {"On a cable: whip on a magnet base", "A whip on a magnet foot, with a cable. It is measured standing on metal.", GD_TO_GATE, 0, 0, GD_SET_SHAPE, GD_SHAPE_MAGNET, 0},
  {"Something else", "Any other shape. The measurement decides. The shape only adds a hint.", GD_TO_GATE, 0, 0, GD_SET_SHAPE, 9, 0},
};
static const gd_row_t gd_r_i6[] GD_RO = {
  {"Shorter than a finger", "Under 8 cm.", GD_TO_RESULT, 0, 0, GD_SET_LENGTH, 1, 0},
  {"About a hand long", "8 to 20 cm.", GD_TO_RESULT, 0, 0, GD_SET_LENGTH, 2, 0},
  {"About a forearm long", "20 to 50 cm.", GD_TO_RESULT, 0, 0, GD_SET_LENGTH, 3, 0},
  {"Longer than that", "Over 50 cm.", GD_TO_RESULT, 0, 0, GD_SET_LENGTH, 4, 0},
  {"Cannot say", "It folds, coils or sits inside something. The answer then stays between two bands.", GD_TO_RESULT, 0, 0, GD_SET_LENGTH, 0, 0},
};
static const gd_row_t gd_r_i7[] GD_RO = {
  {"Tune this antenna", NULL, GD_TO_TUNE, 0, 0, 0, 0, 0},
  {"Grip test", NULL, GD_T8, 0, 0, 0, 0, 0},
  {"What SWR means", NULL, GD_TO_HELP, 0, 0, 0, 0, 0},
  {"Measure again", NULL, GD_I3, GD_R_REDO, 0, 0, 0, 0},
  {"Done", NULL, GD_TO_HOME, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_i7w[] GD_RO = {
  {"Measure again", NULL, GD_I3, GD_R_REDO, 0, 0, 0, 0},
  {"What SWR means", NULL, GD_TO_HELP, 0, 0, 0, 0, 0},
  {"Done", NULL, GD_TO_HOME, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_i8a[] GD_RO = {
  {"Unscrew only the antenna, leave any adapter on: MEASURE", NULL, GD_TO_RESULT, GD_R_MEAS, 0, 0, 0, 0},
  {"Measure again", NULL, GD_I3, GD_R_REDO, 0, 0, 0, 0},
  {"Done", NULL, GD_TO_HOME, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_i8b[] GD_RO = {
  {"Fixed it: measure again", NULL, GD_I3, GD_R_REDO, 0, 0, 0, 0},
  {"Check its connector", NULL, GD_I1, GD_R_REDO, 0, GD_SET_RECHECK, 1, 0},
  {"Done", NULL, GD_TO_HOME, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_again[] GD_RO = {
  {"Measure again", NULL, GD_I3, GD_R_REDO, 0, 0, 0, 0},
  {"Done", NULL, GD_TO_HOME, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_recal[] GD_RO = {
  {"Calibrate again", NULL, GD_TO_RECAL, 0, 0, 0, 0, 0},
  {"Done", NULL, GD_TO_HOME, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_parts[] GD_RO = {
  {"Calibrate again", NULL, GD_TO_RECAL, 0, 0, 0, 0, 0},
  {"Keep it all the same", NULL, GD_TO_KEEP, GD_R_ARM, 'o', 0, 0, 0},
  {"Done", NULL, GD_TO_HOME, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_t0[] GD_RO = {
  {"Carry on: $T, cuts so far: $Q", NULL, GD_TO_GATE, 0, 'r', GD_SET_RESUME, 1, 0},
  {"Start a new run", NULL, GD_T1, GD_R_ARM, 'r', 0, 0, 0},
  {"Start", NULL, GD_T1, 0, 'R', 0, 0, 0},
};
static const gd_row_t gd_r_t1[] GD_RO = {
  {"A wire or rod to cut", "A whip, a wire or the rod of a ground plane. A little is cut off its end, a few times.", GD_TO_KIND_DONE, 0, 0, GD_SET_KIND, GD_KIND_CUT, GD_PIC_CUT},
  {"It slides, or has a screw", "A whip that pulls out, a rod held by a screw, a tip that screws in and out. Nothing is cut.", GD_TO_KIND_DONE, 0, 0, GD_SET_KIND, GD_KIND_SLIDE, GD_PIC_SLIDE},
  {"Two wire legs", "Two wires of the same length, one each way (a dipole). Both are shortened alike.", GD_TO_KIND_DONE, 0, 0, GD_SET_KIND, GD_KIND_LEGS, GD_PIC_LEGS},
  {"Sealed stick or rubber stub", "Moulded or glued shut: nothing to cut and nothing that moves.", GD_T1A, 0, 0, 0, 0, 0},
  {"A board or a chip", "Printed on a circuit board, or a tiny ceramic part.", GD_T1B, 0, 0, 0, 0, 0},
  {"Not sure", "How to tell which of these it is.", GD_T1C, 0, 0, 0, 0, 0},
};
static const gd_row_t gd_r_sealed[] GD_RO = {
  {"What is this antenna", NULL, GD_TO_IDENTIFY, 0, 0, 0, 0, 0},
  {"Back to the guide", NULL, GD_TO_HOME, 0, 0, 0, 0, 0},
};
// T2: every region has these targets. gd_t2_order[] puts them in the region's order and picks, where
// two rows are the same band, the region's one (2 m: 145 MHz in Region 1; 915: a range in Region 3)
static const uint32_t gd_target_khz[] GD_RO = {433920, 868000, 915000, 921500, 1090000, 2440000, 146000, 145000, 156800, 462600};
enum { GD_T2_PRESETS = 8, GD_T2_OTHER = 10 };
static const gd_row_t gd_r_t2[] GD_RO = {
  {"433 MHz", "LoRa, remote controls, weather sensors.", GD_TO_TARGET_DONE, 0, 0, GD_SET_TARGET, 0, 0},
  {"868 MHz", "LoRa and Meshtastic in Europe, sensors.", GD_TO_TARGET_DONE, 0, 0, GD_SET_TARGET, 1, 0},
  {"915 MHz", "LoRa and Meshtastic in the Americas and Australia.", GD_TO_TARGET_DONE, 0, 0, GD_SET_TARGET, 2, 0},
  {"915-928 MHz", "LoRa and Meshtastic. Tuned for the middle, 921.5 MHz.", GD_TO_TARGET_DONE, 0, 0, GD_SET_TARGET, 3, 0},
  {"1090 MHz", "Aircraft tracking (ADS-B).", GD_TO_TARGET_DONE, 0, 0, GD_SET_TARGET, 4, 0},
  {"2.4 GHz", "WiFi and Bluetooth. Tuned for the middle, 2440 MHz.", GD_TO_TARGET_DONE, 0, 0, GD_SET_TARGET, 5, 0},
  {"146 MHz", "The 2 m ham band.", GD_TO_TARGET_DONE, 0, 0, GD_SET_TARGET, 6, 0},
  {"145 MHz", "The 2 m ham band.", GD_TO_TARGET_DONE, 0, 0, GD_SET_TARGET, 7, 0},
  {"156.8 MHz", "Marine radio, channel 16.", GD_TO_TARGET_DONE, 0, 0, GD_SET_TARGET, 8, 0},
  {"462.6 MHz", "GMRS and FRS radios.", GD_TO_TARGET_DONE, 0, 0, GD_SET_TARGET, 9, 0},
  {"Another frequency", "Type any frequency from 100 to 3000 MHz.", GD_T2A, 0, 0, 0, 0, 0},
};
static const uint8_t gd_t2_order[3][GD_T2_PRESETS + 1] GD_RO = {
  {1, 0, 7, 5, 4, 8, 2, 9, GD_T2_OTHER},     // Region 1
  {2, 0, 6, 5, 4, 8, 9, 1, GD_T2_OTHER},     // Region 2
  {3, 0, 6, 5, 4, 8, 9, 1, GD_T2_OTHER},     // Region 3
};
static const gd_row_t gd_r_t3[] GD_RO = {
  {"No: plain wire or rod", "The same metal from end to end. The guide works each cut out from the frequency alone.", GD_TO_GATE, 0, 0, GD_SET_COIL, 0, 0},
  {"Yes: a coil or a thick part", "A coil, a spring or a fat section makes it act longer than it is. The guide asks its length and cuts in smaller steps.", GD_T3A, 0, 0, GD_SET_COIL, 1, 0},
  {"Cannot tell", "It is treated as if it had a coil: smaller steps and a few more rounds. Nothing is lost.", GD_T3A, 0, 0, GD_SET_COIL, 1, 0},
};
static const gd_row_t gd_r_t4[] GD_RO = {
  {"No cable: MEASURE", NULL, GD_TO_RESULT, GD_R_MEAS, 0, GD_SET_CABLE, 0, 0},
  {"Yes, a cable: MEASURE", NULL, GD_TO_RESULT, GD_R_MEAS, 0, GD_SET_CABLE, 1, 0},
};
// T6. The rows that confirm a cut are the plan's (D7): the first is the default, and the two that
// record something take a second choice
static const gd_row_t gd_r_cut[] GD_RO = {
  {"I cut that much: measure", NULL, GD_TO_RESULT, GD_R_MEAS | GD_R_ARM | GD_R_DEFAULT, 0, 0, 0, 0},
  {"I cut a different amount", NULL, GD_T6M, 0, 0, 0, 0, 0},
  {"Stop here", NULL, GD_T9, GD_R_ARM, 0, 0, 0, 0},
};
static const gd_row_t gd_r_slide[] GD_RO = {
  {"Live view", NULL, GD_T7, GD_R_MEAS | GD_R_DEFAULT, 0, 0, 0, 0},
  {"Measure again", NULL, GD_TO_RESULT, GD_R_MEAS, 0, 0, 0, 0},
  {"Stop here", NULL, GD_T9, GD_R_ARM, 0, 0, 0, 0},
};
static const gd_row_t gd_r_retry[] GD_RO = {
  {"Measure again", NULL, GD_TO_RESULT, GD_R_MEAS | GD_R_DEFAULT, 0, 0, 0, 0},
  {"Touch test", NULL, GD_T8, 0, 0, 0, 0, 0},
  {"Stop here", NULL, GD_T9, GD_R_ARM, 0, 0, 0, 0},
};
static const gd_row_t gd_r_reached[] GD_RO = {
  {"Finish", NULL, GD_T9, GD_R_DEFAULT, 0, 0, 0, 0},
  {"Touch test", NULL, GD_T8, 0, 0, 0, 0, 0},
  {"Measure again", NULL, GD_TO_RESULT, GD_R_MEAS, 0, 0, 0, 0},
};
static const gd_row_t gd_r_rough[] GD_RO = {
  {"Calibrate again", NULL, GD_TO_RECAL, 0, 0, 0, 0, 0},
  {"Stop here", NULL, GD_T9, GD_R_ARM, 0, 0, 0, 0},
};

//------------------------------------------------------------------------------
// Steps
//------------------------------------------------------------------------------
#define GD_ROWS(a) .n_rows = (uint8_t)(sizeof a / sizeof a[0]), .rows = a
#define GD_RESULT_I  .kind = GD_CARD, .flags = GD_F_DATA | GD_F_RESULT | GD_F_WARN, .back = GD_I5
#define GD_ADVICE(f) .kind = GD_GRAPH, .flags = GD_F_DATA | GD_F_RESULT | GD_F_TARGET | (f), .back = GD_T4
#define GD_TOUCHED(f) .kind = GD_CARD, .flags = GD_F_DATA | GD_F_RESULT | (f), .back = GD_T8, .key = "CARRY ON", .key_next = GD_TO_RESULT, .key_flags = GD_R_REDO

// What each step says, under its heading: paragraphs divided by '\n' (gd_body in dt_guide_scr.c says how
// a paragraph is marked). Arrays with names, and not string constants in the table, so that this text goes
// into the guide's own section. Headings, rows and their notes are short and stay string constants.
static const char gd_b_g0[] GD_RO =
  "?k!Last run stopped in step $x: switch off and on once";
static const char gd_b_i0[] GD_RO =
  "The three parts from the box: OPEN, SHORT and LOAD, usually stamped O, S and L. And an adapter, if the antenna's plug has a hole in its middle.\n"
  "The guide first measures the three parts, once: about 3 minutes. Then the antenna goes on.\n"
  GD_SAFE_1 "\n" GD_SAFE_2 "\n"
  "To choose a row: hold the jog right until LET GO shows, then let go. Or tap the row; if it is not highlighted yet, tap it again.";
static const char gd_b_i0b[] GD_RO =
  "They come in the tester's box: three small gold plugs marked O, S and L, or OPEN, SHORT and LOAD.\n"
  "If they are lost, ask a shop for an SMA calibration kit with male plugs: an open, a short and a 50 ohm load.\n"
  "Without them the guide cannot measure. The tester's other screens work as before.";
static const char gd_b_i1a[] GD_RO =
  "A HOLE with a loose nut is a reverse plug (RP-SMA). PORT 1 has a hole too. Screwed together nothing touches in the middle, however tight.\n"
  "It needs an adapter: RP-SMA female to SMA male. One end has a pin and an outside thread, the other a pin and a loose nut.\n"
  "Without it the tester reads an empty port.";
static const char gd_b_i1b[] GD_RO =
  "A HOLE with an outside thread is a socket, like PORT 1 itself. Two sockets cannot be screwed together.\n"
  "It needs a coupler: SMA male to SMA male. Both ends have a pin and a loose nut.";
static const char gd_b_i1c[] GD_RO =
  "A PIN with an outside thread is a reverse socket (RP-SMA).\n"
  "It needs an adapter: RP-SMA male to SMA male. Both ends have a loose nut. One has a hole, the other a pin.\n"
  "!Never a plain coupler here: it would press pin against pin and damage both.";
static const char gd_b_i1x[] GD_RO =
  "PORT 1 takes SMA plugs: small and gold, with a thread about 6 mm across.\n"
  "Bigger plugs (BNC, N, PL-259, TV plugs) and tiny snap-on ones (U.FL) each need their own adapter to SMA male.\n"
  "With it fitted, the end that goes on PORT 1 must show a PIN and a loose nut.";
static const char gd_b_i2a[] GD_RO =
  "A puck or box on a thin cable is nearly always a GPS antenna with an amplifier inside.\n"
  "The amplifier only works when its receiver feeds it, and it hides the antenna behind it. A reading here would say nothing true.\n"
  "That does not mean it is broken. It cannot be tested this way.";
static const char gd_b_c_empty[] GD_RO =
  "Take the LOAD off, leave PORT 1 empty. Nothing else fitted: no adapter, no cable.\n"
  "This last reading checks the three parts against each other.\n"
  "Your own calibrations (Calibrate menu) are not touched.";
static const char gd_b_i3[] GD_RO =
  "Look into both connectors: one side needs a PIN, the other a HOLE.\n"
  "?aFit the adapter to the antenna first, then both to PORT 1.\n"
  "?eNo adapter is fitted, so expect the tester to find no contact.\n"
  "?mStand its magnet base on a metal sheet or a car roof.\n"
  "Finger-tight is enough. Then keep hands and metal away from the antenna.\n"
  "?i!PORT 1: never a radio, a router or anything powered.\n"
  "?I" GD_SAFE_1 "\n?I" GD_SAFE_2 "\n"
  "?s*Stopped. Nothing was saved.";
static const char gd_b_i5[] GD_RO =
  "?WEach dip is a frequency the antenna is tuned for. Click = next dip. Hold right = look closer.\n"
  "?wNo dip here that can be named. Hold right = what that means.";
static const char gd_b_i5z[] GD_RO =
  "*$f\n^$R\n?d^2:1 WIDTH $l\n?x^echo of $E";
static const char gd_b_i7[] GD_RO =
  "?q+$C\n?q^$F\n?QAt $M usually: $U\n?p^Could also be: $A\n" GD_NO_ADAPT "\n"
  "*$R|$b\n?d^2:1 WIDTH $l\n?h^No dip seen from 5 to 6 GHz\n"
  "?n~$N\n" GD_OHM75 "\n~A good SWR shows where it is tuned, not how well it sends.\n" GD_REGION;
static const char gd_b_i7w[] GD_RO =
  GD_PIN "\n" GD_NO_ADAPT "\nAt $M usually: $U\n*$R|$b\n"
  "A dip this shallow can mean a poor antenna, a wrong or loose adapter, or an antenna made for TV sockets (75 ohm).\n" GD_OHM75 "\n" GD_REGION;
static const char gd_b_i8a[] GD_RO =
  GD_PIN "\nFrom 100 MHz to 6 GHz nearly all of the signal came back.\n"
  "One more reading shows which it is: a joint that does not touch, or an antenna that does nothing.";
static const char gd_b_i8b[] GD_RO =
  GD_PIN "\nIt reads the same as with nothing screwed on.\n"
  "?eNo adapter was fitted. A HOLE with a loose nut needs one to connect.\n"
  "Next, tightness: finger-tight, with no wobble at any joint.\n"
  "Then look for a centre pin that is bent or pushed in.";
static const char gd_b_i8c[] GD_RO =
  GD_PIN "\nThe reading changed when the antenna came off, so it does connect. But from 100 MHz to 6 GHz the signal goes in and all of it comes back.\n"
  "It is broken inside, or made for a frequency outside 100 MHz to 6 GHz.";
static const char gd_b_i8d[] GD_RO =
  "At every frequency the centre pin is joined straight to the metal shell.\n"
  "A few antennas are built that way, mostly for below 100 MHz. More often a wire inside has come loose or the plug is crushed.\n"
  "Look for damage at the plug and at every joint.";
static const char gd_b_i8e[] GD_RO =
  GD_PIN "\nThe best spot is near $f, and even there most of the signal comes back (SWR $s).\n"
  "It is not tuned for anything from 100 MHz to 6 GHz, or a joint in between is poor.";
static const char gd_b_i8f[] GD_RO =
  "Almost nothing comes back at any frequency, as with the LOAD from the kit.\n"
  "An antenna is tuned for some frequencies and not for others. This is a dummy load, an attenuator, or a very long thin cable.";
static const char gd_b_i8g[] GD_RO =
  "The curve goes up and down in even steps. That pattern comes from a length of cable, not from an antenna.\n"
  "At its far end the cable is open or badly joined. Check the plug at the antenna end.\n"
  "?mA whip on a magnet base must stand on metal.";
static const char gd_b_i8h[] GD_RO =
  "The reading shows more signal coming back than went out. That cannot be, so the calibration no longer fits the tester.\n"
  "It happens after a big change in temperature, or when a part sat loose while calibrating.\n"
  "The antenna was not judged.";
static const char gd_b_i8i[] GD_RO =
  "The calibration was only just made and still does not fit. One of the three parts was the wrong one, sat loose, or is damaged.\n"
  "Read the stamps: O, S, L. Screw each one fully home.\n" GD_NOT_SAVED "\n"
  "?oWas PORT 1 empty for the last reading? If it was, and this comes up again, keep it and see what it shows.";
static const char gd_b_i8j[] GD_RO =
  "The dips from $f up are evenly spaced echoes of one main dip. Their spacing puts that main dip below 100 MHz, where the guide cannot look.\n"
  "It is probably an antenna for FM radio, CB or shortwave. For those, use Antenna Check on the main menu.";
static const char gd_b_i8k[] GD_RO =
  "Near $f less comes back (SWR $s), but the curve has no dip there that one band could be read from.\n"
  "An antenna for many bands at once reads like this. So does a long thin cable, or an antenna tuned just outside 100 MHz to 6 GHz.\n"
  "Is it screwed on directly? Then look at the graph: the parts of the curve under the SWR 2 line are where it works.";
static const char gd_b_t0[] GD_RO =
  "Cutters or a file, and a ruler with millimetres.\n"
  "The antenna on its real mount, with its ground. Tuned loose on a table, it comes out the wrong length.\n"
  "?CThe three parts from the box (OPEN, SHORT, LOAD), to calibrate first.\n"
  GD_SAFE_1 "\n" GD_SAFE_2;
static const char gd_b_t1a[] GD_RO =
  "Its length is fixed inside the cover. There is nothing to cut and nothing to slide.\n"
  "The guide can still say what it is tuned for.";
static const char gd_b_t1b[] GD_RO =
  "A printed or chip antenna is tuned with small parts on its board, and with tools the guide does not have.\n"
  "The guide can still say what it is tuned for.";
static const char gd_b_t1c[] GD_RO =
  "Bare metal at the tip, or a cap that pulls off the end: it can be cut.\n"
  "A part that moves in and out, or a small screw in its side: it slides.\n"
  "Two wires going opposite ways from one point: two legs.\n"
  "One sealed piece, or a pattern on a board: it cannot be tuned.\n"
  "Press BACK and choose the row that fits.";
static const char gd_b_t3a[] GD_RO =
  "From where it leaves the plug to its tip. Click the jog to change it: first in steps of 10 mm, then in steps of 1 mm.";
static const char gd_b_t4[] GD_RO =
  GD_PIN "\n"
  "Put it on its mount, with its ground, where it will be used. Hands and metal things well away.\n"
  "!Unplug the antenna cable from the radio and put that end on PORT 1.\n"
  "!Long wire or outdoor antenna: touch its centre pin to the metal shell first.\n"
  "?s*Stopped. Nothing was changed.\n"
  "*Is there a cable between PORT 1 and the antenna?";
static const char gd_b_t5[] GD_RO =
  "Finding the dip nearest to $t.";
static const char gd_b_t6_cut[] GD_RO =
  GD_NUMBERS "\nCut $c off the tip. No more: a cut cannot be undone, so the guide always asks for less than it reckons.";
static const char gd_b_t6_legs[] GD_RO =
  GD_NUMBERS "\nFold the end of each leg back by $c first, and measure. Cut only once the fold has proved right. Both legs alike.";
static const char gd_b_t6_shorten[] GD_RO =
  GD_NUMBERS "\nSlide it in by about $p of its length. Then set it exactly in the live view.";
static const char gd_b_t6_lengthen[] GD_RO =
  GD_NUMBERS "\nSlide it out by about $p of its length. Then set it exactly in the live view.";
static const char gd_b_t6_push_in[] GD_RO =
  "Slide or screw it all the way in, then lengthen it bit by bit in the live view.\n"
  "For a target this low the guide cannot see a dip that starts out too long.";
static const char gd_b_t6_rough[] GD_RO =
  "The calibration no longer fits the tester, so nothing is advised from this reading.\nThe antenna was not judged.";
static const char gd_b_t6_no_dip[] GD_RO =
  GD_PIN "\nNothing dips anywhere near $t. It is far too long or too short for that, or it does not connect.\n"
  "To look over every frequency, go to the guide's first screen and choose What is this antenna.";
static const char gd_b_t6_not_steady[] GD_RO =
  "Two readings one after the other differ: $w, then $f.\n"
  "Something moves: a loose joint, a hand near the antenna, a cable that swings. Nothing is advised until two readings agree.";
static const char gd_b_t6_third[] GD_RO =
  "Dip $f, target $t.\nIt is about 3 times too long: this dip is its third mode. Its main dip is near $3.\n"
  "Small cuts would never get there. Shorten it to about a third, then start again.";
static const char gd_b_t6_too_long[] GD_RO =
  "Dip $f, target $t.\nIt is far too long for $t: its main dip is below 100 MHz, where the guide cannot look. The dip followed here is not the one to tune.\n"
  "Shorten it to about a third, then start again.";
static const char gd_b_t6_wrong_way[] GD_RO =
  "After the last change the dip moved away from the target: it was at $w and is at $f now.\n"
  "Shortening never does that. Check what was cut, and that nothing else changed: the mount, the cable, things nearby.";
static const char gd_b_t6_no_move[] GD_RO =
  "After the last cut the dip hardly moved: it was at $w and is at $f now.\n"
  "The piece that was cut is not what sets the frequency, or the cut was much smaller than said.";
static const char gd_b_t6_far_off[] GD_RO =
  "The dip is at $f, more than a quarter below the target $t.\n"
  "That is too far for small cuts. Is this the right antenna for $t? To find out, go to the guide's first screen and choose What is this antenna.";
static const char gd_b_t6_on_target[] GD_RO =
  "Dip $f, target $t. SWR at the target $S: $G.\nNothing more to cut.";
static const char gd_b_t6_right_len[] GD_RO =
  "Dip $f, target $t. SWR at the target $S: $G.\nThe dip is on the target, but the SWR stays high. More cutting will not help: this is not a matter of length.\n"
  "Look at its ground or mount, the joint at the plug, and the cable.";
static const char gd_b_t6_too_short[] GD_RO =
  "The dip is at $f, above the target $t.\nIt is already too short: never cut it. It can only be made longer, with a new wire or a longer element.";
static const char gd_b_t6_good[] GD_RO =
  "Dip $f, target $t. SWR at the target $S: $G.\nThe next cut would be smaller than a hand can cut. Stop here.";
static const char gd_b_t6_close[] GD_RO =
  "Dip $f, target $t. SWR at the target $S: $G.\nThe length is as near as cutting by hand allows, and the SWR is still high. What is left is not a matter of length: ground, mount or cable.";
static const char gd_b_t6_on_freq[] GD_RO =
  "Dip $f, target $t. SWR at the target $S.\n^through the cable: the real figure is worse\nThe dip is on the target. Through a cable the guide stops here: it cannot judge the SWR.";
static const char gd_b_t6m[] GD_RO =
  "As near as the ruler shows. Click the jog to change it, in steps of 0.5 mm.";
static const char gd_b_t7[] GD_RO =
  "The reading is only true with your hand off the antenna.";
static const char gd_b_t8[] GD_RO =
  "?GThis checks whether the cable has become part of the antenna. If it has, every reading shifts with how the cable lies, and cut amounts cannot be trusted.\n"
  "?GHold the cable in your fist, a hand's width from the antenna, and keep holding.\n"
  "?gThis checks whether the antenna needs the tester and your hand to work.\n"
  "?gWrap a hand round the tester's case, close to PORT 1, and keep holding.\n"
  "Then press MEASURE. The guide compares this reading with the last one.";
static const char gd_b_t8_quiet[] GD_RO =
  "Holding it changed nothing that matters: the dip stayed at $f.\n"
  "?GThe cable is not part of the antenna. Cut amounts can be trusted.\n"
  "?gThe tester and your hand are not part of the antenna.";
static const char gd_b_t8_not_quiet[] GD_RO =
  "Holding it moved the dip: from $w to $f.\n"
  "?GThe cable is working as part of the antenna, so a reading changes with how the cable lies. No cut amounts are shown until this test reads QUIET.\n"
  "?GGive the antenna its ground or radials, or clip a ferrite on the cable close to it.\n"
  "?gThe antenna uses the tester and your hand as its other half. On its own radio it will read differently.";
static const char gd_b_t8_cannot[] GD_RO =
  "Both readings are too flat to compare. This test changes nothing.\nTry it again once there is a clear dip.";
static const char gd_b_t8_refused[] GD_RO =
  "This test compares two readings of one dip, and there is no dip that stays put.\nNothing was measured and nothing was changed.";
static const char gd_b_t9[] GD_RO =
  "TARGET\t$t\nDIP NOW\t$f\nSWR AT TARGET\t$S $G\n?b^~through the cable: the real figure is worse\n"
  "STARTED AT\t$0, SWR $1\n?FCUTS\t$n, $m in all\n?fCUTS\tnone\n"
  "?lTOUCH TEST\tQUIET\n?tTOUCH TEST\tNOT QUIET\n?L?TTOUCH TEST\tnot done\n" GD_OHM75;
static const char gd_b_x_stopped[] GD_RO =
  "The guide stopped this measurement itself: it took too long, it got no reading, or a check of its own work failed.\n" GD_NOT_SAVED "\n"
  "?oNothing else was changed. " GD_STOP_NEXT "\n"
  "?ONothing was saved and nothing was changed. " GD_STOP_NEXT;
static const char gd_b_x_halt[] GD_RO =
  "#$k\nLet go of the jog. Switch off and on.";
static const char gd_b_x_usb[] GD_RO =
  "#Switch off, unplug USB, switch on\n"
  "A computer was seen on the USB socket, but it has not set the link up. In that state the tester can restart by itself, so the guide does not measure.\n"
  "A charger is fine, and so is a computer that set the link up.";
static const char gd_b_x_batt[] GD_RO =
  "Battery too low to calibrate. Nothing was changed.\n"
  "Charge the tester, then calibrate. Measuring with a calibration that is already stored still works.";
static const char gd_b_x_niy[] GD_RO =
  "This part of the Antenna Guide is not built yet.\n"
  "What is this antenna works.\nNothing was measured and nothing was saved.\n"
  "The tester's other screens work as before.";

static const gd_step_t gd_steps[GD_STEPS] GD_RO = {
  [GD_G0] = {.name = "G0", .kind = GD_CHOICE, .back = GD_TO_MENU, .ask = "Antenna Guide",
    .body = gd_b_g0, GD_ROWS(gd_r_g0)},

  // What is this antenna
  [GD_I0] = {.name = "I0", .kind = GD_CARD, .back = GD_G0, .skip_when = 'c', .skip_to = GD_I1, .ask = "You will need",
    .body = gd_b_i0,
    GD_ROWS(gd_r_i0)},
  [GD_I0B] = {.name = "I0_no_parts", .kind = GD_CARD, .back = GD_TO_PREV, .ask = "The three parts",
    .body = gd_b_i0b},
  [GD_I1] = {.name = "I1", .kind = GD_CHOICE, .back = GD_TO_PREV, .skip_when = 'v', .skip_to = GD_T2, .ask = "Check its connector", GD_ROWS(gd_r_i1)},
  [GD_I1A] = {.name = "I1_hole_nut", .kind = GD_CARD, .flags = GD_F_WARN, .back = GD_I1, .ask = "It will not connect",
    .body = gd_b_i1a,
    GD_ROWS(gd_r_i1a)},
  [GD_I1B] = {.name = "I1_hole_thread", .kind = GD_CARD, .back = GD_I1, .ask = "It needs a coupler",
    .body = gd_b_i1b,
    GD_ROWS(gd_r_adapter)},
  [GD_I1C] = {.name = "I1_pin_thread", .kind = GD_CARD, .back = GD_I1, .ask = "It needs a reverse adapter",
    .body = gd_b_i1c,
    GD_ROWS(gd_r_adapter)},
  [GD_I1X] = {.name = "I1_other", .kind = GD_CARD, .back = GD_I1, .ask = "Another connector",
    .body = gd_b_i1x,
    GD_ROWS(gd_r_adapter)},
  [GD_I2] = {.name = "I2", .kind = GD_CHOICE, .back = GD_I1, .ask = "What shape is it?", GD_ROWS(gd_r_i2)},
  [GD_I2A] = {.name = "I2_puck", .kind = GD_CARD, .back = GD_I2, .ask = "Cannot test this one",
    .body = gd_b_i2a,
    .key = "DONE", .key_next = GD_TO_HOME},

  // The calibration gate
  [GD_C_PART] = {.name = "C", .kind = GD_CALSTEP, .back = GD_TO_PREV, .key = "MEASURE", .key_next = GD_C_EMPTY, .key_flags = GD_R_MEAS | GD_R_CAL},
  [GD_C_EMPTY] = {.name = "C_empty", .kind = GD_CARD, .back = GD_C_PART, .pic = GD_PIC_EMPTY, .label = "CALIBRATE \x80 STEP 4 OF 4", .ask = "Now nothing on PORT 1",
    .body = gd_b_c_empty,
    .key = "MEASURE", .key_next = GD_TO_ATTACH, .key_flags = GD_R_MEAS | GD_R_CAL},

  [GD_I3] = {.name = "I3", .kind = GD_CARD, .back = GD_I2, .pic = GD_PIC_CHAIN, .ask = "Screw it on PORT 1",
    .body = gd_b_i3,
    .key = "MEASURE", .key_next = GD_TO_RESULT, .key_flags = GD_R_MEAS},
  [GD_I5] = {.name = "I5", .kind = GD_GRAPH, .flags = GD_F_DATA | GD_F_TABLE, .back = GD_I3,
    .body = gd_b_i5,
    .key = "CLOSER", .key_next = GD_I5Z},
  [GD_I5Z] = {.name = "I5_closeup", .kind = GD_GRAPH, .flags = GD_F_DATA | GD_F_CLOSEUP, .back = GD_I5, .label = "DIP $d OF $D",
    .body = gd_b_i5z,
    .key = "WHAT IS IT", .key_next = GD_TO_RESULT},
  [GD_I6] = {.name = "I6", .kind = GD_CHOICE, .flags = GD_F_DATA, .back = GD_I5Z, .ask = "How long is it?", GD_ROWS(gd_r_i6)},
  [GD_I7] = {.name = "I7", .kind = GD_CARD, .flags = GD_F_DATA | GD_F_RESULT, .back = GD_I5Z, .label = "TUNED FOR", .head = "$H",
    .body = gd_b_i7,
    GD_ROWS(gd_r_i7)},
  [GD_I7W] = {.name = "I7w", .kind = GD_CARD, .flags = GD_F_DATA | GD_F_RESULT | GD_F_WARN, .back = GD_I5Z, .label = "WEAK DIP AT", .head = "$H",
    .body = gd_b_i7w,
    GD_ROWS(gd_r_i7w)},
  [GD_I8A] = {.name = "I8a", GD_RESULT_I, .pic = GD_PIC_CHAIN_OFF, .head = "NO DIP FOUND",
    .body = gd_b_i8a,
    GD_ROWS(gd_r_i8a)},
  [GD_I8B] = {.name = "I8b", GD_RESULT_I, .head = "NO CONTACT",
    .body = gd_b_i8b,
    GD_ROWS(gd_r_i8b)},
  [GD_I8C] = {.name = "I8c", GD_RESULT_I, .head = "NO DIP FOUND",
    .body = gd_b_i8c,
    GD_ROWS(gd_r_again)},
  [GD_I8D] = {.name = "I8d", GD_RESULT_I, .head = "READS AS A SHORT",
    .body = gd_b_i8d,
    GD_ROWS(gd_r_again)},
  [GD_I8E] = {.name = "I8e", GD_RESULT_I, .head = "NO CLEAR DIP",
    .body = gd_b_i8e,
    GD_ROWS(gd_r_again)},
  [GD_I8F] = {.name = "I8f", GD_RESULT_I, .head = "READS AS A LOAD",
    .body = gd_b_i8f,
    GD_ROWS(gd_r_again)},
  [GD_I8G] = {.name = "I8g", GD_RESULT_I, .head = "IT IS THE CABLE",
    .body = gd_b_i8g,
    GD_ROWS(gd_r_again)},
  [GD_I8H] = {.name = "I8h", GD_RESULT_I, .head = "CALIBRATE AGAIN",
    .body = gd_b_i8h,
    GD_ROWS(gd_r_recal)},
  [GD_I8I] = {.name = "I8i", .kind = GD_CARD, .flags = GD_F_DATA | GD_F_RESULT | GD_F_WARN, .back = GD_TO_PREV, .ask = "Check the three parts",
    .body = gd_b_i8i,
    GD_ROWS(gd_r_parts)},
  [GD_I8J] = {.name = "I8j", GD_RESULT_I, .head = "BELOW 100 MHz",
    .body = gd_b_i8j,
    GD_ROWS(gd_r_again)},

  // Tune an antenna
  [GD_T0] = {.name = "T0", .kind = GD_CARD, .back = GD_TO_PREV, .ask = "You will need",
    .body = gd_b_t0,
    GD_ROWS(gd_r_t0)},
  [GD_T1] = {.name = "T1", .kind = GD_CHOICE, .back = GD_T0, .ask = "What kind is it?", GD_ROWS(gd_r_t1)},
  [GD_T1A] = {.name = "T1_sealed", .kind = GD_CARD, .back = GD_T1, .ask = "Cannot be tuned",
    .body = gd_b_t1a,
    GD_ROWS(gd_r_sealed)},
  [GD_T1B] = {.name = "T1_board", .kind = GD_CARD, .back = GD_T1, .ask = "Cannot be tuned",
    .body = gd_b_t1b,
    GD_ROWS(gd_r_sealed)},
  [GD_T1C] = {.name = "T1_not_sure", .kind = GD_CARD, .back = GD_T1, .ask = "How to tell",
    .body = gd_b_t1c},
  [GD_T2] = {.name = "T2", .kind = GD_CHOICE, .back = GD_TO_PREV, .ask = "Tune it for what?", GD_ROWS(gd_r_t2)},
  [GD_T2A] = {.name = "T2_number_pad", .kind = GD_PAD, .back = GD_T2, .ask = "Frequency in MHz", .key = "OK", .key_next = GD_TO_TARGET_DONE},
  [GD_T3] = {.name = "T3", .kind = GD_CHOICE, .back = GD_T2, .ask = "Any coil in it?", GD_ROWS(gd_r_t3)},
  [GD_T3A] = {.name = "T3_length", .kind = GD_AMOUNT, .back = GD_T3, .ask = "How long is it now?",
    .body = gd_b_t3a,
    .key = "OK", .key_next = GD_TO_GATE},
  [GD_T4] = {.name = "T4", .kind = GD_CARD, .back = GD_TO_ASKED, .ask = "Set it up for real",
    .body = gd_b_t4,
    GD_ROWS(gd_r_t4)},
  [GD_T5] = {.name = "T5", .kind = GD_GRAPH, .flags = GD_F_DATA | GD_F_TARGET, .back = GD_T4,
    .body = gd_b_t5},
  [GD_T6_CUT] = {.name = "T6_cut", GD_ADVICE(0), .head = "CUT $c",
    .body = gd_b_t6_cut,
    GD_ROWS(gd_r_cut)},
  [GD_T6_LEGS] = {.name = "T6_each_leg", GD_ADVICE(0), .head = "EACH LEG $c",
    .body = gd_b_t6_legs,
    GD_ROWS(gd_r_cut)},
  [GD_T6_SHORTEN] = {.name = "T6_shorten", GD_ADVICE(0), .head = "SHORTEN $p",
    .body = gd_b_t6_shorten,
    GD_ROWS(gd_r_slide)},
  [GD_T6_LENGTHEN] = {.name = "T6_lengthen", GD_ADVICE(0), .head = "LENGTHEN $p",
    .body = gd_b_t6_lengthen,
    GD_ROWS(gd_r_slide)},
  [GD_T6_PUSH_IN] = {.name = "T6_all_the_way_in", GD_ADVICE(0), .head = "ALL THE WAY IN",
    .body = gd_b_t6_push_in,
    GD_ROWS(gd_r_slide)},
  [GD_T6_ROUGH] = {.name = "T6_calibrate_again", GD_ADVICE(GD_F_WARN), .head = "CALIBRATE AGAIN",
    .body = gd_b_t6_rough,
    GD_ROWS(gd_r_rough)},
  [GD_T6_NO_DIP] = {.name = "T6_no_dip", GD_ADVICE(GD_F_WARN), .head = "NO DIP FOUND",
    .body = gd_b_t6_no_dip,
    GD_ROWS(gd_r_retry)},
  [GD_T6_NOT_STEADY] = {.name = "T6_not_steady", GD_ADVICE(GD_F_WARN), .head = "NOT STEADY",
    .body = gd_b_t6_not_steady,
    GD_ROWS(gd_r_retry)},
  [GD_T6_THIRD] = {.name = "T6_third_mode", GD_ADVICE(GD_F_WARN), .head = "FAR TOO LONG",
    .body = gd_b_t6_third,
    GD_ROWS(gd_r_retry)},
  [GD_T6_TOO_LONG] = {.name = "T6_too_long_to_see", GD_ADVICE(GD_F_WARN), .head = "TOO LONG TO SEE",
    .body = gd_b_t6_too_long,
    GD_ROWS(gd_r_retry)},
  [GD_T6_WRONG_WAY] = {.name = "T6_wrong_way", GD_ADVICE(GD_F_WARN), .head = "WRONG WAY",
    .body = gd_b_t6_wrong_way,
    GD_ROWS(gd_r_retry)},
  [GD_T6_NO_MOVE] = {.name = "T6_did_not_move", GD_ADVICE(GD_F_WARN), .head = "DID NOT MOVE",
    .body = gd_b_t6_no_move,
    GD_ROWS(gd_r_retry)},
  [GD_T6_FAR_OFF] = {.name = "T6_far_off_target", GD_ADVICE(GD_F_WARN), .head = "FAR OFF TARGET",
    .body = gd_b_t6_far_off,
    GD_ROWS(gd_r_retry)},
  [GD_T6_ON_TARGET] = {.name = "T6_on_target", GD_ADVICE(GD_F_GOOD), .head = "ON TARGET",
    .body = gd_b_t6_on_target,
    GD_ROWS(gd_r_reached)},
  [GD_T6_RIGHT_LEN] = {.name = "T6_right_length", GD_ADVICE(0), .head = "RIGHT LENGTH",
    .body = gd_b_t6_right_len,
    GD_ROWS(gd_r_reached)},
  [GD_T6_TOO_SHORT] = {.name = "T6_too_short", GD_ADVICE(GD_F_WARN), .head = "TOO SHORT",
    .body = gd_b_t6_too_short,
    GD_ROWS(gd_r_reached)},
  [GD_T6_GOOD] = {.name = "T6_good_enough", GD_ADVICE(GD_F_GOOD), .head = "GOOD ENOUGH",
    .body = gd_b_t6_good,
    GD_ROWS(gd_r_reached)},
  [GD_T6_CLOSE] = {.name = "T6_close_as_it_gets", GD_ADVICE(0), .head = "CLOSE AS IT GETS",
    .body = gd_b_t6_close,
    GD_ROWS(gd_r_reached)},
  [GD_T6_ON_FREQ] = {.name = "T6_on_frequency", GD_ADVICE(GD_F_GOOD), .head = "ON FREQUENCY",
    .body = gd_b_t6_on_freq,
    GD_ROWS(gd_r_reached)},
  [GD_T6M] = {.name = "T6_other_amount", .kind = GD_AMOUNT, .flags = GD_F_DATA, .back = GD_TO_PREV, .ask = "How much did you cut?",
    .body = gd_b_t6m,
    .key = "MEASURE", .key_next = GD_TO_RESULT, .key_flags = GD_R_MEAS},
  [GD_T7] = {.name = "T7", .kind = GD_GRAPH, .flags = GD_F_DATA | GD_F_LIVE | GD_F_TARGET, .back = GD_TO_RESULT, .ask = "Adjust, let go, read",
    .body = gd_b_t7,
    .key = "DONE", .key_next = GD_TO_RESULT, .key_flags = GD_R_MEAS | GD_R_REDO},
  [GD_T8] = {.name = "T8", .kind = GD_CARD, .flags = GD_F_DATA, .back = GD_TO_RESULT, .ask = "$j test",
    .body = gd_b_t8,
    .key = "MEASURE", .key_next = GD_TO_RESULT, .key_flags = GD_R_MEAS},
  [GD_T8_QUIET] = {.name = "T8_quiet", GD_TOUCHED(GD_F_GOOD), .head = "QUIET",
    .body = gd_b_t8_quiet},
  [GD_T8_NOT_QUIET] = {.name = "T8_not_quiet", GD_TOUCHED(GD_F_WARN), .head = "NOT QUIET",
    .body = gd_b_t8_not_quiet},
  [GD_T8_CANNOT] = {.name = "T8_cannot_tell", GD_TOUCHED(0), .head = "CANNOT TELL",
    .body = gd_b_t8_cannot},
  [GD_T8_REFUSED] = {.name = "T8_no_steady_dip", GD_TOUCHED(GD_F_WARN), .head = "NO STEADY DIP",
    .body = gd_b_t8_refused},
  [GD_T9] = {.name = "T9", .kind = GD_CARD, .flags = GD_F_DATA | GD_F_RESULT, .back = GD_TO_RESULT, .head = "FINISHED",
    .body = gd_b_t9,
    .key = "DONE", .key_next = GD_TO_HOME},

  // Stops and refusals
  [GD_X_STOPPED] = {.name = "X_stopped", .kind = GD_CARD, .flags = GD_F_DATA | GD_F_RESULT | GD_F_WARN, .back = GD_TO_PREV, .head = "STOPPED $k",
    .body = gd_b_x_stopped},
  // (Placed last in the list of steps, so that no other step's number in a result code changed)
  [GD_I8K] = {.name = "I8k", GD_RESULT_I, .head = "NO SINGLE DIP",
    .body = gd_b_i8k,
    GD_ROWS(gd_r_again)},
  // (Stands in for the screen of rule 6b, which the port will draw with its own text call)
  [GD_X_HALT] = {.name = "X_guide_stopped", .kind = GD_CARD, .flags = GD_F_DATA | GD_F_WARN, .back = GD_TO_NOWHERE, .ask = "GUIDE STOPPED",
    .body = gd_b_x_halt},
  [GD_X_USB] = {.name = "X_usb", .kind = GD_CARD, .flags = GD_F_WARN, .back = GD_TO_PREV, .ask = "Cannot measure now",
    .body = gd_b_x_usb},
  [GD_X_BATT] = {.name = "X_battery", .kind = GD_CARD, .flags = GD_F_WARN, .back = GD_TO_PREV, .ask = "Battery too low",
    .body = gd_b_x_batt},
  [GD_X_NIY] = {.name = "X_not_yet", .kind = GD_CARD, .back = GD_TO_PREV, .ask = "Not in this build yet",
    .body = gd_b_x_niy},
};

// The guide's help page, which is also what the verdict's row "What SWR means" opens
static const char gd_help_page[] GD_RO =
  "#WHAT SWR MEANS\nThe tester sends a small signal into the antenna and measures how much comes straight back. A tuned antenna sends it out instead.\n"
  "SWR 1.0 is perfect: nothing comes back. Up to 1.5 is GOOD, up to 2 is OK. At 3 a quarter comes back, and most radios start to struggle.\n"
  "The frequency where the least comes back shows as a dip in the graph. That is what the antenna is tuned for. A good SWR shows where it is tuned, not how well it sends.\n"
  "#GETTING AROUND\nClick the jog left or right to move. To choose, hold it right until LET GO shows, then let go. To go back, hold it left the same way.\n"
  "Or tap a row to highlight it, and tap the highlighted row to choose. While the guide measures, tap anywhere to stop it.";

// What the verdict calls a band: the frequency first, then what uses it (plan D5). The classifier
// that picks one is dt_guide_math.c, whose rows (dt_guide_tab.h) are in this order.
typedef struct { const char *band, *use; } gd_family_t;
static const gd_family_t gd_families[] GD_RO = {
  {"118-137 MHz", "aircraft radio"},
  {"144-148 MHz", "2 m ham radio"},
  {"150-162 MHz", "business, marine and weather radio"},
  {"174-240 MHz", "DAB radio, VHF TV, for 75 ohm"},
  {"222 MHz", "1.25 m ham radio"},
  {"430-450 MHz", "70 cm ham radio"},
  {"433 MHz", "LoRa, remote controls, sensors"},
  {"446 MHz", "PMR446 walkie-talkies"},
  {"462-467 MHz", "GMRS and FRS radios"},
  {"470-694 MHz", "TV, for 75 ohm"},
  {"617-960 MHz", "mobile phones, low bands"},
  {"868 MHz", "LoRa, Meshtastic, sensors"},
  {"915 MHz", "LoRa, Meshtastic"},
  {"978 and 1090 MHz", "aircraft tracking (ADS-B)"},
  {"1.2 GHz", "23 cm ham radio, GPS L2 and L5"},
  {"1575 MHz", "GPS and other satellite positioning"},
  {"1.7-2.7 GHz", "mobile phones, high bands"},
  {"2.4 GHz", "WiFi, Bluetooth"},
  {"3.5 GHz", "5G, CBRS"},
  {"5 GHz", "WiFi, video links"},
  {"477 MHz", "UHF CB radio"},
};
#define GD_FAMILIES ((int)(sizeof gd_families / sizeof gd_families[0]))
enum { GD_FAM_868 = 11, GD_FAM_915 = 12 };

//------------------------------------------------------------------------------
// State
//------------------------------------------------------------------------------
enum { GD_FLOW_NONE, GD_FLOW_IDENTIFY, GD_FLOW_TUNE };
enum { GD_FWD, GD_BACK };
enum { GD_WAY_FLOW = 0x03, GD_WAY_VERDICT = 0x04, GD_WAY_SET = 0x80 };
#ifdef DT_GUIDE_TEST
typedef struct { uint32_t cond; uint8_t on, banner, usb, batt, crumb, cal_warn, cal; uint8_t run_kind, run_cuts; uint32_t run_khz; } gd_test_t;
extern int gd_test_cut;                // (dt_guide_scr.c)
#endif
static struct {
  uint8_t step, sel, armed;
  uint8_t flow, from_verdict, seen_need, stopped;
  uint8_t resumed, recheck;                                    // a stored run is carried on; the connector is looked at once more
  uint8_t adapter, shape, kind, coil, cable, length, touch;    // the answers, and what the touch test last read (1 QUIET, 2 NOT QUIET)
  uint8_t conn;                                                // the connector as it was answered: the row + 1
  uint8_t cal, cal_part, cal_run;                              // a guide calibration exists; the part being measured; one is being made
  uint8_t cal_warn, cal_new;                                   // what the last part reads like instead (dt_screens.h); no survey has fitted the calibration yet
  uint8_t partial;                                             // G.d is a job's that is not over: only the graph and STOPPED show it
  uint8_t from[GD_STEPS], sel_of[GD_STEPS];                    // the step each was reached from, and the row that was highlighted there
  uint8_t way_of[GD_STEPS];                                    // ... and which flow that was in (GD_WAY_...), for BACK to put back
  struct { uint8_t have, kind, coil, n_cuts; uint32_t target_khz; } run;   // the stored tuning run: nothing stores or loads one yet
  uint32_t target_khz;
  uint16_t amount, len_mm;                                     // a cut being corrected, in 0.1 mm; the antenna's length
  uint8_t amount_step;
  char pad[GD_PAD_LEN + 1];
  uint8_t pad_key;
  const char *pad_err;
  gd_data_t d;
  gd_view_t v;
  char prog[24];                                               // the line that says how far a job without a graph is (made as it is drawn)
  uint8_t fresh;                                               // the step has changed and its screen is not on the panel yet
  systime_t drawn;                                             // when it came to be
#ifdef DT_GUIDE_TEST
  gd_test_t test;
#endif
} G;

// Conditions that need something done, for the banner line (plan D8), in its order. Nothing
// looks at the calibration's age yet.
static const char *const gd_banners[] GD_RO = {
  NULL,
  "USB: switch off, unplug it, switch on",
  "Battery too low to calibrate",
  "Calibration is old: calibrate again",
};
static GD_FN const char *gd_banner(void) {
#ifdef DT_GUIDE_TEST
  if (G.test.banner && G.test.banner < sizeof gd_banners / sizeof gd_banners[0]) return gd_banners[G.test.banner];
#endif
  if (gp_usb_refuses()) return gd_banners[1];
  if (gp_batt_low()) return gd_banners[2];
  return NULL;
}
// Rule 8: a computer was seen on USB and has not set the link up
static GD_FN int gd_usb_refuses(void) {
#ifdef DT_GUIDE_TEST
  if (G.test.usb) return 1;
#endif
  return gp_usb_refuses();
}
// Rule 9: too low to calibrate
static GD_FN int gd_batt_low(void) {
#ifdef DT_GUIDE_TEST
  if (G.test.batt) return 1;
#endif
  return gp_batt_low();
}

static GD_FN int gd_foreign(void) {
  if (!G.d.have) return 0;
  return dt_itu == DT_ITU_R1 ? G.d.family == GD_FAM_915 : G.d.family == GD_FAM_868;
}

static GD_FN uint32_t gd_conds(void) {
  uint32_t c = 0;
  const gd_data_t *d = &G.d;
  if (G.adapter == GD_ADAPTER_ON) c |= GD_COND('a');
  if (G.cable) c |= GD_COND('b');
  if (G.cal) c |= GD_COND('c');
  if (G.adapter == GD_ADAPTER_LEFT_OFF) c |= GD_COND('e');
  if (G.flow == GD_FLOW_IDENTIFY) c |= GD_COND('g');
  if (G.seen_need) c |= GD_COND('i');
  if (dt_itu == DT_ITU_R1) c |= GD_COND('j');
  if (G.touch == 1) c |= GD_COND('l');
  if (G.shape == GD_SHAPE_MAGNET) c |= GD_COND('m');
  if (G.cal_run) c |= GD_COND('o');
  if (G.stopped) c |= GD_COND('s');
  if (G.touch == 2) c |= GD_COND('t');
  if (G.run.have) c |= GD_COND('r');
  if (dt_itu == DT_ITU_R3) c |= GD_COND('u');
  if (G.from_verdict) c |= GD_COND('v');
  if (d->have && !d->n_dips) c |= GD_COND('w');
  if (gp_crumb_found()) c |= GD_COND('k');
  if (DT_CFG_FLAGS & DT_FLAG_Z75) c |= GD_COND('z');
  if (d->have) {
    const gd_dip_t *dip = &d->dip[d->dip_sel < GD_DIPS_MAX ? d->dip_sel : 0];
    if (d->n_dips && dip->lo_khz) c |= GD_COND('d');
    if (d->n_dips && dip->echo_of) c |= GD_COND('x');
    if (!d->n_cuts) c |= GD_COND('f');
    if (gd_foreign()) c |= GD_COND('n');
    if (d->also < GD_FAMILIES) c |= GD_COND('p');
    if (d->conf != GD_CONF_NONE) c |= GD_COND('q');
    if (d->notes & GD_N_NO_5G) c |= GD_COND('h');
    if ((d->notes & GD_N_LENGTH) && !G.length) c |= GD_COND('y');
  }
#ifdef DT_GUIDE_TEST
  c |= G.test.cond;                               // h, y and k, for the sheets
#endif
  return c;
}
static GD_FN int gd_is(uint32_t conds, uint8_t when) {
  if (!when) return 1;
  return (when & 32) ? (conds & GD_COND(when)) != 0 : (conds & GD_COND(when)) == 0;
}

// The port measures, and no made-up measurement of the simulator's stands in for it
static GD_FN int gd_live(void) {
#ifdef DT_GUIDE_TEST
  if (G.test.on) return 0;
#endif
  return gp_measures();
}
// A row that leads to a part that is not built. On the guide's first screen Tune an antenna stays, and says so.
static GD_FN int gd_unbuilt(uint8_t step, const gd_row_t *r) {
  return gd_live() && (r->next == GD_X_NIY || r->next == GD_T8 || (r->next == GD_TO_TUNE && step != GD_G0));
}

// The rows of step `step` that are shown now, into G.v
static GD_FN void gd_rows(uint8_t step) {
  const gd_step_t *st = &gd_steps[step];
  uint32_t c = gd_conds();
  G.v.n_rows = 0;
  for (int i = 0; i < st->n_rows && G.v.n_rows < GD_ROWS_MAX; i++) {
    const gd_row_t *r = &st->rows[i];
    if (step == GD_T2) {
      if (i > GD_T2_PRESETS) break;
      r = &gd_r_t2[gd_t2_order[dt_itu == DT_ITU_R1 ? 0 : dt_itu == DT_ITU_R3 ? 2 : 1][i]];
    }
    if (gd_is(c, r->when) && !gd_unbuilt(step, r)) G.v.row[G.v.n_rows++] = r;
  }
}

// The steps besides the graph on which a job runs: the calibration's, and the one that takes the antenna off
static GD_FN int gd_on_card(void) { return G.step == GD_C_PART || G.step == GD_C_EMPTY || G.step == GD_I8A; }
static GD_FN int gd_busy(void) {
  if (gd_on_card()) return gd_live() && G.d.have && G.d.phase != GD_PH_READY;
  return gd_steps[G.step].kind == GD_GRAPH && !(gd_steps[G.step].flags & GD_F_LIVE) && G.d.have && G.d.phase != GD_PH_READY;
}
static GD_FN uint8_t gd_attach(void);

// The one place a step changes (plan D8). A measurement that is running ends here, RF goes off and
// averaging back to automatic (gp_stop).
static GD_FN void gd_set_step(uint8_t step, uint8_t how) {
  gp_stop();
  uint32_t c = gd_conds();
  for (int n = 0; n < 4 && step < GD_STEPS; n++) {            // a step that is passed over, and the one after it
    const gd_step_t *st = &gd_steps[step];
    if (!st->skip_when || !gd_is(c, st->skip_when)) break;
    step = st->skip_to;
  }
  if (step >= GD_STEPS) step = GD_G0;
  // Nothing measured, or not to its end: no screen with a figure. (A calibration takes the place of
  // the survey before it: BACK from there is to where the antenna is screwed on.)
  if ((gd_steps[step].flags & GD_F_DATA) && (!G.d.have || (G.partial && step != GD_I5 && step != GD_X_STOPPED))) step = gp_measures() ? gd_attach() : GD_X_NIY;
  if (G.partial && G.step == GD_X_STOPPED && step != GD_X_STOPPED) { G.d.have = 0; G.partial = 0; }   // what a stopped job left is gone with its screen
  if (how == GD_FWD && step != G.step) {
    G.from[step] = G.step >= GD_I1A && G.step <= GD_I1X ? GD_I1 : G.step;   // BACK passes over a card about an adapter
    G.sel_of[G.step] = G.sel;
    G.way_of[step] = (uint8_t)(GD_WAY_SET | G.flow | (G.from_verdict ? GD_WAY_VERDICT : 0));
  } else if (how == GD_BACK && (G.way_of[step] & GD_WAY_SET)) {   // back in the flow this step was reached in
    G.flow = G.way_of[step] & GD_WAY_FLOW;
    G.from_verdict = (G.way_of[step] & GD_WAY_VERDICT) != 0;
  }
  if (step != G.step) G.fresh = 1;
  if (step != GD_I3 && step != GD_T4) G.stopped = 0;
  if (step == GD_I0 || step == GD_T0) G.seen_need = 1;
  if (step == GD_T8_QUIET) G.touch = 1;
  if (step == GD_T8_NOT_QUIET) G.touch = 2;
  if (step != GD_C_PART && step != GD_C_EMPTY && step != GD_X_STOPPED && step != GD_X_USB && step != GD_X_BATT && step != GD_I8I) G.cal_run = 0;
  if (step != GD_C_PART) G.cal_warn = 0;
  G.step = step;
  G.armed = 0;
  gd_rows(step);
  G.sel = 0;
  if (how == GD_BACK && G.sel_of[step] < G.v.n_rows) G.sel = G.sel_of[step];
  else for (int i = 0; i < G.v.n_rows; i++) {
    if (G.v.row[i]->flags & GD_R_DEFAULT) G.sel = (uint8_t)i;
    if (step == GD_T2 && G.v.row[i]->set == GD_SET_TARGET && gd_target_khz[G.v.row[i]->val] == G.target_khz) G.sel = (uint8_t)i;   // the last target
  }
  if (step == GD_I5 || step == GD_I5Z) G.sel = G.d.dip_sel;
  if (step == GD_T2A) { G.pad[0] = 0; G.pad_key = 0; G.pad_err = NULL; }
  if (step == GD_T3A && how == GD_FWD) { if (!G.len_mm) G.len_mm = 100; G.amount_step = 10; }
  if (step == GD_T6M && how == GD_FWD) { G.amount = G.d.cut_mm10; G.amount_step = 5; }
  U.dirty = true;
}

// Where the last measurement leads from here
static GD_FN uint8_t gd_result(uint8_t how) {
  if (how == GD_BACK) return G.d.result;                       // back to the advice or the verdict
  if (gd_live() && G.d.have && !G.partial && G.step >= GD_I5) gp_judge();   // the dip that is highlighted, and the answers as they are now
  switch (G.step) {
    case GD_I3:  return GD_I5;                                 // the graph, also when it shows no dip
    case GD_I5Z: return (gd_conds() & GD_COND('y')) ? GD_I6 : G.d.result;
    case GD_I8A:
    case GD_T8:  return G.d.result2;
  }
  return G.d.result;
}

// Calibrated: screw it on (identify) or set it up (tune)
static GD_FN uint8_t gd_attach(void) {
  return G.flow == GD_FLOW_TUNE ? GD_T4 : G.flow == GD_FLOW_IDENTIFY ? GD_I3 : GD_G0;
}
// The calibration if there is none yet, then on with what was begun
static GD_FN uint8_t gd_gate(void) {
  if (G.cal) return gd_attach();
  G.cal_part = 0; G.cal_run = 1; G.cal_warn = 0;
  return GD_C_PART;
}

static GD_FN void gd_goto(uint8_t to, uint8_t how) {
  switch (to) {
    case GD_TO_NOWHERE: return;
    case GD_TO_MENU:    dt_go(V_MENU, M_GUIDE); return;
    case GD_TO_HELP:    dt_help_open(); return;
    case GD_TO_PREV:    to = G.from[G.step]; how = GD_BACK; break;
    case GD_TO_HOME:
      G.flow = GD_FLOW_NONE; G.from_verdict = 0; G.seen_need = 0; G.resumed = G.recheck = 0;
      memset(G.way_of, 0, sizeof G.way_of);
      to = GD_G0; how = GD_BACK;
      break;
    case GD_TO_IDENTIFY:
      G.flow = GD_FLOW_IDENTIFY; G.from_verdict = 0;
      G.adapter = G.conn = G.shape = G.length = G.touch = G.recheck = 0;
      to = GD_I0;
      break;
    case GD_TO_TUNE:
      if (gd_live()) { to = GD_X_NIY; break; }                 // before a question is asked, not after the last
      G.from_verdict = G.step == GD_I7;
      G.flow = GD_FLOW_TUNE;
      G.kind = G.coil = G.cable = G.touch = G.resumed = 0;
      G.len_mm = 0;
      to = GD_T0;
      break;
    case GD_TO_CONN_DONE:
      if (G.flow == GD_FLOW_TUNE) to = GD_T2;
      else if (G.recheck && G.shape) to = gd_gate();           // looked at once more after NO CONTACT: the shape is known
      else to = GD_I2;
      G.recheck = 0;
      break;
    case GD_TO_KIND_DONE:   to = GD_I1; break;                 // (which passes itself over after a verdict)
    case GD_TO_TARGET_DONE: to = G.kind != GD_KIND_SLIDE ? GD_T3 : gd_gate(); break;
    case GD_TO_ASKED:       to = G.resumed ? GD_T0 : G.kind == GD_KIND_SLIDE ? GD_T2 : G.coil ? GD_T3A : GD_T3; how = GD_BACK; break;
    case GD_TO_GATE:        to = gd_gate(); break;
    case GD_TO_ATTACH:      to = gd_attach(); break;
    case GD_TO_RECAL:       G.cal_part = 0; G.cal_run = 1; G.cal_warn = 0; to = GD_C_PART; break;
    case GD_TO_KEEP:                                           // the empty port did not read as one, and the calibration is wanted all the same
      if (gp_cal_save() == 1) { G.d.have = 0; to = gd_attach(); break; }
      G.d.stop_code = GD_STOP_FLASH; G.partial = 1;
      G.cal_part = 0; G.cal_run = 1;                           // BACK from there is to make another
      gd_set_step(GD_X_STOPPED, GD_FWD);
      G.from[GD_X_STOPPED] = GD_C_PART;
      return;
    case GD_TO_RESULT:      to = gd_result(how); break;
  }
  gd_set_step(to, how);
}

// A job of the port ended by itself, not by a press or a tap: to the screen that says why. BACK
// from there leads to where the measurement was started. Nothing of the job is kept.
static GD_FN void gd_job_ended(uint8_t to, uint8_t code) {
  uint8_t origin = G.step == GD_C_PART || G.step == GD_C_EMPTY ? G.step : G.step == GD_T5 ? GD_T4 : GD_I3;
  G.d.phase = GD_PH_READY;
  G.d.trace_n = 0;
  G.d.stop_code = code;
  G.partial = 1;
  if (to != GD_X_STOPPED) { G.d.have = 0; G.partial = 0; }
  gd_set_step(to, GD_FWD);
  G.from[to] = origin;
}

// A job of the port is done, its signal off. The graph says READY; its highlight is the dip a verdict would be about.
static GD_FN void gd_survey_done(void) {
  G.partial = 0;
  G.sel = G.d.dip_sel;
  G.fresh = 1;                                                 // (a tap that was meant to stop it does not answer the next screen)
}
// One part of the calibration is in flash; warn: what it reads like instead of itself
static GD_FN void gd_next_part(void) {
  G.cal_warn = 0;
  G.fresh = 1;
  U.dirty = true;
  if (G.cal_part < 2) G.cal_part++;
  else gd_goto(GD_C_EMPTY, GD_FWD);
}
static GD_FN void gd_part_done(uint8_t warn) {
  G.d.have = 0; G.partial = 0;
  if (warn) { G.cal_warn = warn; G.fresh = 1; U.dirty = true; return; }
  gd_next_part();
}
// PORT 1 empty: it reads as it should, and the calibration is stored; or it does not, and nothing was saved
static GD_FN void gd_empty_done(int ok) {
  G.partial = 0;
  if (ok) { G.d.have = 0; G.cal_new = 1; gd_goto(GD_TO_ATTACH, GD_FWD); return; }
  gd_set_step(GD_I8I, GD_FWD);
}

// Everything that would measure comes through here: the three parts and the empty port, the survey
// that follows "Screw it on PORT 1", and the reading with the antenna off, each as a job of the
// port. Those of tuning lead to "Not in this build yet", or in the simulator to the step after it
// with a made-up measurement in G.d.
static GD_FN void gd_measure(uint8_t next, uint8_t flags) {
  if (gd_usb_refuses()) { gd_set_step(GD_X_USB, GD_FWD); return; }
  if ((flags & GD_R_CAL) && gd_batt_low()) { gd_set_step(GD_X_BATT, GD_FWD); return; }
#ifdef DT_GUIDE_TEST
  if (G.test.on && G.d.have) {
    if (G.step == GD_C_PART && G.cal_part < 2) { G.cal_part++; U.dirty = true; return; }
    if (G.step == GD_C_EMPTY) G.cal = 1;
    gd_goto(next, (flags & GD_R_REDO) ? GD_BACK : GD_FWD);
    return;
  }
#endif
  if (gp_measures() && (G.step == GD_C_PART || G.step == GD_C_EMPTY)) {
    if (!gp_cal_begun() && (G.step == GD_C_EMPTY || G.cal_part)) { gd_goto(GD_TO_RECAL, GD_BACK); return; }   // (the console's erase came in between)
    memset(&G.d, 0, sizeof G.d);                               // the survey before it was made with another calibration
    G.d.have = 1; G.d.phase = GD_PH_HANDS_OFF;
    G.partial = 1; G.cal_warn = G.stopped = 0;
    gp_start(G.step == GD_C_PART ? GD_JOB_CAL : GD_JOB_EMPTY);
    return;
  }
  if (gp_measures() && (G.step == GD_I3 || G.step == GD_I8A) && !G.cal) { gd_goto(GD_TO_GATE, GD_FWD); return; }
  if (gp_measures() && G.step == GD_I3) {
    memset(&G.d, 0, sizeof G.d);
    G.d.have = 1; G.d.phase = GD_PH_HANDS_OFF;
    G.partial = 1;
    gd_set_step(GD_I5, GD_FWD);
    if (G.step == GD_I5) gp_start(GD_JOB_SURVEY);
    else { G.d.have = 0; G.partial = 0; }
    return;
  }
  if (gp_measures() && G.step == GD_I8A) { G.stopped = 0; gp_start(GD_JOB_PIN); return; }   // (the survey stays in G.d: it is what this is compared with)
  gd_set_step(GD_X_NIY, GD_FWD);
}

// A measurement that is running is stopped by any press or tap (rule 3). Back to where it was
// started, which says that it stopped and that nothing was kept.
static GD_FN void gd_cancel(void) {
  uint8_t to = G.step == GD_I5 ? GD_I3 : GD_T4;
  G.d.phase = GD_PH_READY;
  if (gd_on_card()) {                                          // begun on the screen it ran on
    gp_stop();
    if (G.step != GD_I8A) { G.d.have = 0; G.partial = 0; }
    G.stopped = 1;
    U.dirty = true;
    return;
  }
  G.partial = 0;
  G.d.have = 0;
  G.stopped = 1;
  gd_set_step(to, GD_BACK);
  G.stopped = 1;
}

static GD_FN void gd_record(const gd_row_t *r) {
  switch (r->set) {
    case GD_SET_ADAPTER: G.adapter = r->val; break;
    case GD_SET_SHAPE:   G.shape = r->val; break;
    case GD_SET_KIND:    G.kind = r->val; break;
    case GD_SET_COIL:    G.coil = r->val; break;
    case GD_SET_CABLE:   G.cable = r->val; break;
    case GD_SET_LENGTH:  G.length = r->val; break;
    case GD_SET_TARGET:  G.target_khz = gd_target_khz[r->val]; break;
    case GD_SET_RECHECK: G.recheck = 1; break;
    case GD_SET_RESUME:  G.kind = G.run.kind; G.coil = G.run.coil; G.target_khz = G.run.target_khz; G.resumed = 1; break;
  }
}

// The number pad: 100 to 3000 MHz, one decimal
static GD_FN void gd_pad_press(int key) {
  static const char keys[12] = {'1', '2', '3', '4', '5', '6', '7', '8', '9', '.', '0', '<'};
  int n = (int)strlen(G.pad);
  G.pad_key = (uint8_t)key;
  G.pad_err = NULL;
  U.dirty = true;
  if (key < 12) {
    char c = keys[key];
    char *dot = strchr(G.pad, '.');
    if (c == '<') { if (n) G.pad[n - 1] = 0; }
    else if (c == '.') { if (!dot && n && n < GD_PAD_LEN - 1) { G.pad[n] = c; G.pad[n + 1] = 0; } }
    else if (n < GD_PAD_LEN && !(dot && dot[1]) && (dot || n < 4)) { G.pad[n] = c; G.pad[n + 1] = 0; }
    return;
  }
  uint32_t khz = 0;
  const char *p = G.pad;
  while (*p >= '0' && *p <= '9') khz = khz * 10 + (uint32_t)(*p++ - '0');
  khz *= 1000;
  if (*p == '.' && p[1]) khz += (uint32_t)(p[1] - '0') * 100;
  if (khz > 3000000 && khz <= 6000000) { G.pad_err = "Not above 3000 MHz: up there 1 mm moves the dip too far to tune by."; return; }
  if (khz < 100000 || khz > 3000000) { G.pad_err = "Type a frequency from 100 to 3000 MHz."; return; }
  G.target_khz = khz;
  gd_goto(gd_steps[G.step].key_next, GD_FWD);
}

// Chosen: by a hold of the jog to the right, the main key, or a tap on the highlighted row
static GD_API void gd_choose(void) {
  const gd_step_t *st = &gd_steps[G.step];
  uint8_t next = st->key_next, flags = st->key_flags;
  if (gd_busy()) { gd_cancel(); return; }
  if (G.step == GD_C_PART && G.cal_warn == 4) { G.cal_part = G.cal_warn = 0; U.dirty = true; return; }   // REDO OPEN: the screen asks for it, MEASURE reads it
  if (st->kind == GD_PAD) { gd_pad_press(G.pad_key); return; }
  if (G.step == GD_T3A && G.amount_step == 10) { G.amount_step = 1; U.dirty = true; return; }   // the tens are set: now the ones
  if (G.v.n_rows) {
    const gd_row_t *r = G.v.row[G.sel < G.v.n_rows ? G.sel : 0];
    if ((r->flags & GD_R_ARM) && G.armed != G.sel + 1) { G.armed = (uint8_t)(G.sel + 1); U.dirty = true; return; }
    gd_record(r);
    if (G.step == GD_I1) G.conn = (uint8_t)(G.sel + 1);         // (its rows are in the order the classifier counts connectors in)
    next = r->next; flags = r->flags;
  } else if (!st->key) return;
  if (G.step == GD_I5 && !G.d.n_dips) next = GD_TO_RESULT;     // nothing to look closer at: what that means
  if (st->flags & GD_F_TABLE) G.d.dip_sel = G.sel;
  if (flags & GD_R_MEAS) gd_measure(next, flags);
  else gd_goto(next, (flags & GD_R_REDO) ? GD_BACK : GD_FWD);
}

static GD_API void gd_back(void) {
  const gd_step_t *st = &gd_steps[G.step];
  if (gd_busy()) { gd_cancel(); return; }
  if (G.step == GD_C_PART && G.cal_part) { G.cal_part--; G.cal_warn = G.stopped = 0; U.dirty = true; return; }
  if (G.step == GD_T3A && G.amount_step == 1) { G.amount_step = 10; U.dirty = true; return; }
  if (st->flags & GD_F_LIVE) { gd_choose(); return; }          // the live view ends the same way on a click, a hold or DONE
  gd_goto(st->back, GD_BACK);
}

static GD_API void gd_move(int dir) {
  const gd_step_t *st = &gd_steps[G.step];
  int n = G.v.n_rows;
  if (gd_busy()) { gd_cancel(); return; }
  if (st->flags & GD_F_LIVE) { gd_choose(); return; }
  if (st->kind == GD_PAD) { G.pad_key = (uint8_t)((G.pad_key + GD_PAD_OK + 1 + (dir > 0 ? 1 : -1)) % (GD_PAD_OK + 1)); U.dirty = true; return; }
  if (st->kind == GD_AMOUNT) {
    uint16_t *a = G.step == GD_T6M ? &G.amount : &G.len_mm;
    int v = *a + (dir > 0 ? 1 : -1) * G.amount_step, top = G.step == GD_T6M ? 500 : 3000, low = G.step == GD_T6M ? 0 : 10;
    *a = (uint16_t)(v < low ? low : v > top ? top : v);
    U.dirty = true;
    return;
  }
  if (st->flags & GD_F_TABLE) n = G.d.n_dips;
  if (n < 2) return;
  G.sel = (uint8_t)((G.sel + n + (dir > 0 ? 1 : -1)) % n);
  G.armed = 0;
  U.dirty = true;
}

// Soft key k, counted as dt_set_keys() lists them
static GD_API void gd_key(int k) {
  const gd_step_t *st = &gd_steps[G.step];
  int last = 0;
  while (last < 4 && M.keys[last + 1]) last++;
  if (gd_busy() || (st->flags & GD_F_LIVE)) { gd_choose(); return; }
  if (k == 0) { gd_back(); return; }
  if (st->kind == GD_PAD) { if (k == last) gd_pad_press(GD_PAD_OK); return; }
  if (k == last) { gd_choose(); return; }
  if (st->kind == GD_CALSTEP) { if (G.cal_warn && k == 1) gd_next_part(); return; }      // IGNORE: the check can be wrong, and the person has the part in hand
  gd_move(k == 1 ? -1 : 1);                                    // BACK, up or less, down or more, the main key
}

// A touch at (x, y). 1: it was the guide's. 0: the title or the key row, which dt_touch() handles
// as on every screen. While it measures, a tap anywhere stops it and nothing else (plan D8).
static GD_API int gd_touch(int x, int y) {
  const gd_step_t *st = &gd_steps[G.step];
  if (gd_busy()) { if (!gp_touch_ignored()) gd_cancel(); return 1; }
  if (G.fresh || chVTGetSystemTimeX() - G.drawn < MS2ST(GD_QUIET_MS)) return 1;   // the screen is new: nobody has read it yet
  if (y >= DT_KEYS_Y) return 0;
  if (st->flags & GD_F_LIVE) return 1;                         // only the DONE key ends the live view
  if (y < DT_STATUS_H) return G.step == GD_X_HALT;
  int hit = gd_hit(x, y);
  if (hit >= GD_HIT_PAD) gd_pad_press(hit - GD_HIT_PAD);
  else if (hit >= GD_HIT_DIP) hit -= GD_HIT_DIP;
  if (hit >= 0 && hit < GD_HIT_PAD) {                          // a row or a dip: the first tap highlights, the second chooses
    if (hit == G.sel) gd_choose();
    else { G.sel = (uint8_t)hit; G.armed = 0; U.dirty = true; }
  }
  return 1;
}

static GD_API void gd_open(void) {
  gp_crumb(GD_IN_OPEN);
  dt_go(V_GUIDE, 0);
  gp_own(1);
  gd_goto(GD_TO_HOME, GD_BACK);
  G.fresh = 1;                                                 // a new screen, also when the guide was left on this step
  gp_crumb(0);
}

// The guide's screen has just been drawn (dt_render). From here the time runs after which a tap on
// a new screen is taken.
static GD_API void gd_drawn(void) {
  if (!G.fresh) return;
  G.fresh = 0;
  G.drawn = chVTGetSystemTimeX();
}

// Leaving the guide for another screen (not for its help page): as gd_set_step(), a measurement ends
static GD_API void gd_leave(void) {
  if (gp_own(0) || G.partial) { G.d.have = 0; G.partial = 0; } // a job cut short leaves nothing
  G.d.phase = GD_PH_READY;
  G.stopped = 0;
}

// What dt_ui.c calls for a press, a click, a key and a tap in the guide: the handlers above, each
// between the breadcrumb being set and cleared (plan, section 3, rule 5). gd_open() sets and
// clears it itself, and so do the port's gd_poll() and what it does for the console's erase.
static GD_API void gd_on_choose(void)   { gp_crumb(GD_IN_CHOOSE); gd_choose(); gp_crumb(0); }
static GD_API void gd_on_back(void)     { gp_crumb(GD_IN_BACK); gd_back(); gp_crumb(0); }
static GD_API void gd_on_move(int dir)  { gp_crumb(GD_IN_MOVE); gd_move(dir); gp_crumb(0); }
static GD_API void gd_on_key(int k)     { gp_crumb(GD_IN_KEY); gd_key(k); gp_crumb(0); }
static GD_API int  gd_on_touch(int x, int y) { gp_crumb(GD_IN_TOUCH); int r = gd_touch(x, y); gp_crumb(0); return r; }

static GD_FN const char *gd_region_name(void) {
  return dt_itu == DT_ITU_R1 ? "Europe, Africa" : dt_itu == DT_ITU_R3 ? "Asia, Pacific" : "Americas";
}

// The model of the screen the guide is on
static GD_API void gd_model(void) {
  const gd_step_t *st = &gd_steps[G.step];
  gd_view_t *v = &G.v;
  const gd_data_t *d = &G.d;
  gd_rows(G.step);
  if (G.v.n_rows && G.sel >= G.v.n_rows) G.sel = 0;
  v->st = st; v->steps = gd_steps; v->d = d;
  v->cond = gd_conds();
  v->sel = G.sel; v->armed = G.armed;
  v->busy = (uint8_t)gd_busy();
  v->adapter = G.adapter;
  v->banner = gd_banner();
  if (gd_on_card() && v->busy) {                               // a job without a graph: how far it is
    char *p = G.prog;
    if (d->phase == GD_PH_HANDS_OFF) { strcpy(p, "HANDS OFF "); p[10] = (char)('0' + d->count % 10); p[11] = 0; }
    else { strcpy(p, "MEASURING "); p = dt_fmt_uint(p + 10, (uint32_t)gp_percent()); strcpy(p, " %"); }
    v->banner = G.prog;
  } else if (gd_on_card() && G.stopped) v->banner = "Stopped. Press MEASURE to read it again.";
  v->fam_band = v->fam_use = v->also_band = v->also_use = "";
  if (d->have && d->family >= GD_FAMILIES) v->fam_use = "nothing that the guide has a name for";
  if (d->have && d->family < GD_FAMILIES) { v->fam_band = gd_families[d->family].band; v->fam_use = gd_families[d->family].use; }
  if (d->have && d->also < GD_FAMILIES) { v->also_band = gd_families[d->also].band; v->also_use = gd_families[d->also].use; }
  v->region = gd_region_name();
  v->foreign = !gd_foreign() ? "" : d->family == GD_FAM_915 ? "915 MHz is the US and Australian band; in Europe it is 868 MHz"
             : dt_itu == DT_ITU_R3 ? "868 MHz is the European band; here it is 915 to 928 MHz"
             : "868 MHz is the European band; in the Americas it is 915 MHz";
#ifdef DT_BUILD
  v->build = DT_BUILD;
#else
  v->build = DT_LITEVNA_VERSION;
#endif
  v->crumb = gp_crumb_found();
  v->target_khz = G.target_khz;
  v->stored_khz = G.run.target_khz; v->stored_cuts = G.run.n_cuts;
  v->amount = G.step == GD_T6M ? G.amount : G.len_mm; v->amount_step = G.amount_step; v->amount_mm10 = G.step == GD_T6M;
  memcpy(v->pad, G.pad, sizeof v->pad); v->pad_key = G.pad_key; v->pad_err = G.pad_err;
  M.title = "ANTENNA GUIDE";
  M.cal = -1;                                                  // the status bar's calibration cell is about the bands' calibrations
  M.guide = v;
  M.sel = G.sel;
  M.screen = DT_SCR_GUIDE;
  M.help = G.step != GD_X_HALT;
#ifdef DT_GUIDE_TEST
  if (G.test.crumb) v->crumb = G.test.crumb;
#endif
  if (G.step == GD_X_HALT) { M.keys[0] = NULL; return; }
  if (v->busy && st->kind != GD_CALSTEP) dt_set_keys("STOP", NULL, NULL, NULL);
  else if (st->flags & GD_F_LIVE)   dt_set_keys("DONE", NULL, NULL, NULL);
  else if (st->kind == GD_CALSTEP) {
    M.screen = DT_SCR_CAL_STEP; M.cal_name = "ANTENNA GUIDE";
    M.cal_step = G.cal_part; M.cal_done_mask = (uint8_t)((1 << G.cal_part) - 1);
#ifdef DT_GUIDE_TEST
    if (G.test.on) G.cal_warn = G.test.cal_warn;
#endif
    M.cal_warn = G.cal_warn; M.cal_busy = v->busy;
    if (v->busy) dt_set_keys("STOP", NULL, NULL, NULL);
    else if (M.cal_warn) dt_set_keys("BACK", "IGNORE", M.cal_warn == 4 ? "REDO OPEN" : "MEASURE", NULL);
    else { M.key_wide_last = 1; dt_set_keys("BACK", "MEASURE", NULL, NULL); }
  }
  else if (st->kind == GD_AMOUNT)   dt_set_keys("BACK", DT_KEY_DOWN, DT_KEY_UP, G.step == GD_T3A && G.amount_step == 10 ? "NEXT" : st->key);
  else if (st->kind == GD_PAD)      { M.key_wide_last = 1; dt_set_keys("BACK", "OK", NULL, NULL); }
  else if (v->n_rows)               dt_set_keys(G.step == GD_G0 ? "MENU" : "BACK", "UP", "DOWN", "OK");
  else if ((st->flags & GD_F_TABLE) && !d->n_dips) { M.key_wide_last = 1; dt_set_keys("BACK", "WHAT IS IT", NULL, NULL); }
  else if (st->flags & GD_F_TABLE)  dt_set_keys("BACK", "UP", "DOWN", st->key);
  else if (st->key)                 { M.key_wide_last = 1; dt_set_keys("BACK", st->key, NULL, NULL); }
  else                              dt_set_keys("BACK", NULL, NULL, NULL);
}

#ifdef DT_GUIDE_TEST
//------------------------------------------------------------------------------
// THE SIMULATOR'S TEST ENTRY. Not in the firmware: compile.sh never defines
// DT_GUIDE_TEST. It is the only way to a step that shows a measured figure:
// it puts a made-up measurement into G.d and opens the step asked for.
//------------------------------------------------------------------------------
// With step GD_STEPS it only puts the measurement there, for a walk that begins at the main menu.
static void gd_test_enter(uint8_t step, const gd_data_t *d, const gd_test_t *t) {
  if (t) G.test = *t; else memset(&G.test, 0, sizeof G.test);
  G.test.on = 1;
  G.cal = G.test.cal;
  G.run.have = G.test.run_khz != 0; G.run.kind = G.test.run_kind; G.run.coil = 0; G.run.n_cuts = G.test.run_cuts; G.run.target_khz = G.test.run_khz;
  if (d) { G.d = *d; G.d.have = 1; } else memset(&G.d, 0, sizeof G.d);
  G.partial = 0;
  if (step >= GD_STEPS) return;
  if (U.view != V_GUIDE) dt_go(V_GUIDE, 0);
  gd_set_step(step, GD_FWD);
}
#endif
#endif // DT_GUIDE

#!/usr/bin/env python3
"""Build the LiteVNA 64 user's guide: doc/DipStick-LiteVNA64-Users-Guide.pdf.

The pictures are doc/dt-lv/*.png, drawn by the PC simulator (tools/sim/check_lv.sh).
Needs reportlab, and the DejaVu fonts (found in matplotlib or /usr/share/fonts, or
named with --font-dir). GPL v3 or later, like the rest of DipStick.

    python tools/lv_manual.py [--dry-run] [--out FILE] [--font-dir DIR]
"""
from __future__ import annotations

import argparse
import importlib.util
import logging
import re
from pathlib import Path

from reportlab.lib.colors import Color, HexColor, white
from reportlab.lib.enums import TA_CENTER
from reportlab.lib.pagesizes import letter
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.units import inch
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.platypus import (
    BaseDocTemplate, CondPageBreak, Flowable, Frame, Image, KeepTogether, NextPageTemplate,
    PageBreak, PageTemplate, Paragraph, Preformatted, Spacer, Table, TableStyle,
)
from reportlab.platypus.tableofcontents import TableOfContents

LOG = logging.getLogger("lv_manual")
ROOT = Path(__file__).resolve().parent.parent
PICTURES = ROOT / "doc" / "dt-lv"
NAME = "Erik's Guided Edition"
TITLE = f"DipStick for the LiteVNA 64, {NAME}: User's Guide"
EDITION = "Revision 4 · December 15, 2026 · Firmware V0.2-m1, with notes for V0.1"
REPO = "https://github.com/eriksalo/LiteVNA64-DipStick"

INK, MUTED, RULE = HexColor("#1b1b1b"), HexColor("#5c5c5c"), HexColor("#d4d4d4")
YELLOW, PALE = HexColor("#ffd400"), HexColor("#f6f6f3")
NOTE_COLOURS: dict[str, tuple[Color, Color]] = {
    "WARNING": (HexColor("#c62020"), HexColor("#fdeeee")),
    "CAUTION": (HexColor("#c76a00"), HexColor("#fff5e8")),
    "NOTE": (HexColor("#4a4a4a"), PALE),
    "TIP": (HexColor("#16794a"), HexColor("#ecf8f1")),
}
WIDTH = letter[0] - 1.7 * inch


def style(name: str, **kw: object) -> ParagraphStyle:
    base: dict[str, object] = dict(fontName="DV", fontSize=9, leading=13.2, textColor=INK, spaceAfter=6)
    return ParagraphStyle(name, **(base | kw))


BODY = style("body")
CELL = style("cell", fontSize=8.1, leading=11.2, spaceAfter=0)
HEAD = style("head", fontName="DV-B", fontSize=8.1, leading=11.2, spaceAfter=0, textColor=white)
H1 = style("h1", fontName="DV-B", fontSize=18, leading=23, spaceAfter=10)
H2 = style("h2", fontName="DV-B", fontSize=11.5, leading=15, spaceBefore=9, spaceAfter=5, keepWithNext=1)
ITEM = style("item", leftIndent=17, bulletIndent=2, spaceAfter=3.5)
CAPTION = style("caption", fontSize=7.4, leading=9.8, textColor=MUTED, alignment=TA_CENTER, spaceAfter=0)
CODE = style("code", fontName="DVM", fontSize=7.5, leading=10.8, spaceAfter=0)


def find_fonts(given: Path | None) -> Path:
    candidates = [given] if given else [Path("/usr/share/fonts/truetype/dejavu")]
    spec = importlib.util.find_spec("matplotlib")
    if not given and spec and spec.origin:
        candidates.insert(0, Path(spec.origin).parent / "mpl-data" / "fonts" / "ttf")
    for folder in candidates:
        if folder and (folder / "DejaVuSans.ttf").is_file():
            return folder
    raise FileNotFoundError(f"DejaVuSans.ttf not found in {[str(c) for c in candidates]}; use --font-dir")


def register_fonts(folder: Path) -> None:
    for name, file in (("DV", "DejaVuSans"), ("DV-B", "DejaVuSans-Bold"), ("DVM", "DejaVuSansMono")):
        pdfmetrics.registerFont(TTFont(name, str(folder / f"{file}.ttf")))
    pdfmetrics.registerFontFamily("DV", normal="DV", bold="DV-B", italic="DV", boldItalic="DV-B")


def markup(text: str) -> str:
    """`code` and **bold** to reportlab's tags; everything else is passed through."""
    text = re.sub(r"`([^`]+)`", r'<font name="DVM" size="-0.6">\1</font>', text)
    return re.sub(r"\*\*([^*]+)\*\*", r"<b>\1</b>", text)


def p(text: str, st: ParagraphStyle = BODY) -> Paragraph:
    return Paragraph(markup(text), st)


def steps(*items: str) -> list[Flowable]:
    return [Paragraph(markup(t), ITEM, bulletText=f"{i}.") for i, t in enumerate(items, 1)] + [Spacer(1, 4)]


def bullets(*items: str) -> list[Flowable]:
    return [Paragraph(markup(t), ITEM, bulletText="•") for t in items] + [Spacer(1, 4)]


def note(kind: str, text: str) -> Flowable:
    edge, fill = NOTE_COLOURS[kind]
    box = Table([[Paragraph(f'<font name="DV-B" color="{edge.hexval().replace("0x", "#")}">{kind}</font>  '
                            + markup(text), style("n", fontSize=8.5, leading=12.2, spaceAfter=0))]], colWidths=[WIDTH])
    box.setStyle(TableStyle([
        ("BACKGROUND", (0, 0), (-1, -1), fill), ("LINEBEFORE", (0, 0), (0, -1), 3, edge),
        ("LEFTPADDING", (0, 0), (-1, -1), 10), ("TOPPADDING", (0, 0), (-1, -1), 6),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 7)]))
    return KeepTogether([Spacer(1, 3), box, Spacer(1, 8)])


def code(text: str) -> Flowable:
    box = Table([[Preformatted(text.strip("\n"), CODE)]], colWidths=[WIDTH])
    box.setStyle(TableStyle([("BACKGROUND", (0, 0), (-1, -1), PALE), ("BOX", (0, 0), (-1, -1), 0.5, RULE),
                             ("TOPPADDING", (0, 0), (-1, -1), 6), ("BOTTOMPADDING", (0, 0), (-1, -1), 7)]))
    return KeepTogether([box, Spacer(1, 8)])


def table(head: list[str], rows: list[list[str]], shares: list[float]) -> list[Flowable]:
    data = [[p(c, HEAD) for c in head]] + [[p(c, CELL) for c in r] for r in rows]
    t = Table(data, colWidths=[WIDTH * s / sum(shares) for s in shares], repeatRows=1)
    t.setStyle(TableStyle([
        ("BACKGROUND", (0, 0), (-1, 0), INK), ("VALIGN", (0, 0), (-1, -1), "TOP"),
        ("LINEBELOW", (0, 1), (-1, -1), 0.5, RULE), ("ROWBACKGROUNDS", (0, 1), (-1, -1), [white, PALE]),
        ("TOPPADDING", (0, 0), (-1, -1), 4), ("BOTTOMPADDING", (0, 0), (-1, -1), 5)]))
    return [KeepTogether(t) if len(rows) < 9 else t, Spacer(1, 10)]


def picture(name: str, width: float) -> Image:
    return Image(str(PICTURES / f"{name}.png"), width=width, height=width * 1.5)


def screens(*shown: tuple[str, str], width: float = 1.72 * inch) -> Flowable:
    """A row of screens with a caption under each."""
    t = Table([[picture(n, width) for n, _ in shown], [p(c, CAPTION) for _, c in shown]],
              colWidths=[WIDTH / len(shown)] * len(shown))
    t.setStyle(TableStyle([("ALIGN", (0, 0), (-1, -1), "CENTER"), ("VALIGN", (0, 0), (-1, -1), "TOP"),
                           ("TOPPADDING", (0, 1), (-1, 1), 5), ("BOTTOMPADDING", (0, 0), (-1, 0), 0)]))
    return KeepTogether([Spacer(1, 3), t, Spacer(1, 10)])


class Guide(BaseDocTemplate):
    """Numbers come from the headings' text; this adds contents, bookmarks and page furniture."""

    def __init__(self, path: Path) -> None:
        super().__init__(str(path), pagesize=letter, title=TITLE, author="LiteVNA64-DipStick project",
                         subject="Antenna analyzer firmware for the Zeenko LiteVNA 64", invariant=1)
        frame = Frame(0.85 * inch, 0.8 * inch, WIDTH, letter[1] - 1.6 * inch, 0, 0, 0, 0)
        self.addPageTemplates([PageTemplate("cover", [frame], onPage=self.cover),
                               PageTemplate("page", [frame], onPage=self.furniture)])

    def cover(self, c, _doc) -> None:
        w, h = letter
        c.setFillColor(HexColor("#0b0b0b")); c.rect(0, 0, w, h, fill=1, stroke=0)
        c.setFillColor(YELLOW); c.rect(0, h - 0.22 * inch, w, 0.22 * inch, fill=1, stroke=0)
        c.setFont("DV-B", 46); c.drawString(0.85 * inch, h - 1.65 * inch, "DipStick")
        c.setFillColor(white); c.setFont("DV-B", 21)
        c.drawString(0.85 * inch, h - 2.08 * inch, "for the LiteVNA 64")
        c.setFillColor(YELLOW); c.setFont("DV-B", 14); c.drawString(0.85 * inch, h - 2.46 * inch, NAME)
        c.setFillColor(white); c.setFont("DV", 14); c.drawString(0.85 * inch, h - 2.8 * inch, "User's Guide")
        pw = 2.02 * inch
        for i, name in enumerate(("main-menu", "antenna-check", "guide-verdict")):
            x, y = 0.85 * inch + i * (pw + 0.37 * inch), h - 6.3 * inch
            c.drawImage(str(PICTURES / f"{name}.png"), x, y, pw, pw * 1.5)
            c.setStrokeColor(HexColor("#555555")); c.rect(x, y, pw, pw * 1.5, fill=0)
        c.setFont("DV", 9.5); y = h - 7.0 * inch
        for line in ("Turns the Zeenko LiteVNA 64 into a handheld antenna analyzer:",
                     "pick a band, read the SWR, and see whether to lengthen or shorten."):
            c.drawString(0.85 * inch, y, line); y -= 15
        c.setFillColor(HexColor("#ff9d2e")); y -= 12
        for line in ("EXPERIMENTAL. V0.1 has run on three units, V0.2-m1 on one of them.",
                     "On HW 64-0.3.1 the stock firmware v1.4.10 may not start: read chapter 4 first."):
            c.drawString(0.85 * inch, y, line); y -= 15
        c.setFillColor(HexColor("#b8b8b8")); c.setFont("DV", 8)
        c.drawString(0.85 * inch, 0.98 * inch, EDITION)
        c.drawString(0.85 * inch, 0.8 * inch, "Unofficial version by Erik Salo of DipStick by HamRadioDude (Dude Tested). Not affiliated with Zeenko. GPL v3 or later.")

    def furniture(self, c, doc) -> None:
        w, h = letter
        c.setFillColor(YELLOW); c.rect(0.85 * inch, h - 0.55 * inch, 0.3 * inch, 3, fill=1, stroke=0)
        c.setFillColor(MUTED); c.setFont("DV", 7.5)
        c.drawString(1.25 * inch, h - 0.565 * inch, TITLE)
        c.drawString(0.85 * inch, 0.5 * inch, "V0.2-m1 · experimental")
        c.drawRightString(w - 0.85 * inch, 0.5 * inch, str(doc.page))

    def afterFlowable(self, f: Flowable) -> None:
        if isinstance(f, Paragraph) and f.style.name in ("h1", "h2"):
            level = int(f.style.name[1]) - 1
            text = f.getPlainText()
            key = f"h{self.seq.nextf('heading')}"
            self.canv.bookmarkPage(key)
            self.canv.addOutlineEntry(text, key, level, closed=level == 0)
            self.notify("TOCEntry", (level, text, self.page, key))


def h1(text: str) -> list[Flowable]:
    return [CondPageBreak(4.6 * inch), Spacer(1, 14), Paragraph(text, H1)]


def h2(text: str, room: float = 1.3) -> list[Flowable]:
    """room: inches that must be left on the page, for a heading followed by a table kept whole."""
    return [CondPageBreak(room * inch), Paragraph(text, H2)]


def contents() -> list[Flowable]:
    toc = TableOfContents(dotsMinLevel=0)
    toc.tableStyle = TableStyle([("VALIGN", (0, 0), (-1, -1), "TOP"), ("LEFTPADDING", (0, 0), (-1, -1), 0), ("RIGHTPADDING", (0, 0), (-1, -1), 0),
                                 ("TOPPADDING", (0, 0), (-1, -1), 1), ("BOTTOMPADDING", (0, 0), (-1, -1), 1)])
    toc.levelStyles = [style("t1", fontName="DV-B", fontSize=8.4, leading=10.6, spaceBefore=1.5, spaceAfter=0),
                       style("t2", fontSize=7.6, leading=9, leftIndent=16, spaceAfter=0, textColor=MUTED)]
    return [NextPageTemplate("page"), PageBreak(), Paragraph("Contents", style("ct", fontName="DV-B", fontSize=18, leading=23)), toc,
            PageBreak()]


def ch_about() -> list[Flowable]:
    return [
        *h1("1  About this guide"),
        p("DipStick turns the LiteVNA 64 into an antenna analyzer you can use outdoors with one hand. It answers "
          "the two questions you have at the antenna: **how good is it here**, and **do I make it longer or shorter?** "
          "It also measures coax, scans a whole group of bands, and can look at an antenna you know nothing about."),
        p("It replaces the unit's firmware. The screens come from DipStick by HamRadioDude (Dude Tested); the part that drives "
          "the hardware is AetherVNA by the AetherSDR project. **Erik's Guided Edition** is the name of this version, by Erik Salo. Newer V0.2 builds "
          "with the Antenna Guide show it at switch-on and in Settings > About."),
        *h2("1.1  Which firmware this describes"),
        p("The text and pictures describe **V0.2-m1**, the build with the Antenna Guide. At the time of writing it has not been "
          "released: you build it from source. The file on the Releases page is **V0.1**. Where the two differ, the guide "
          "says so. Settings > About shows which one your unit runs."),
        *table(["", "V0.1 (Releases page)", "V0.2-m1 (build from source)"], [
            ["**Tested**", "On three real units, by their owners. No reading was compared with an independent instrument", "In a PC simulator, and briefly on one of those units: it installs, makes the guide's calibration and measures antennas"],
            ["**Antenna Guide**", "No: the menu has nine rows", "Yes: What is this antenna. Tune an antenna is not built yet"],
            ["**Holding the jog**", "Acts after half a second, while you hold", "Acts when you **let go**, after LET GO shows"],
            ["**2.4 GHz band**", "No", "Yes"],
            ["**Settings > Firmware update**", "Press twice: goes to the bootloader", "Shows a page of instructions; restarts nothing"],
            ["**About screen**", "Version only", "Version and build id"],
        ], [1.15, 1.9, 1.9]),
        p("The pictures are the firmware's own screens, drawn by its own code on a PC. **The measurements in them are made up.** "
          "The Cable Check and Coax Test pictures come from the NanoVNA-H4 build, which shares those screens."),
        *h2("1.2  Will it work on my unit?"),
        *bullets("**LiteVNA 64 only.** Not the LiteVNA 62 or 67, and not any NanoVNA.",
                 "Look at the HW version on the back label. Owners report V0.1 working on **64-0.3**, **64-0.3.1** and **64-0.3.2**. "
                 "**64-0.3.3** has no report yet: if you try it, please say how it went.",
                 "The Antenna Guide has run on 64-0.3.1 only.",
                 "It measures from **50 kHz to 3 GHz**, and to 6 GHz in the Antenna Guide only."),
    ]


def ch_safety() -> list[Flowable]:
    return [
        *h1("2  Safety"),
        note("WARNING", "**Never connect PORT 1 to anything that transmits or carries power:** a radio, an amplifier, a router, a TV "
             "socket. It destroys the input. The unit cannot tell that something is powered and will not warn you. "
             "Take the antenna off its radio first."),
        note("WARNING", "**Lightning and static.** Do not measure when a storm is near. Discharge long antennas and coax before you "
             "connect them: touch the centre conductor to the shield."),
        note("CAUTION", "**Connectors.** Finger-tight is enough. Never join a pin to a pin: it damages both. Support heavy cables so they "
             "do not hang from the port."),
        note("CAUTION", "**Battery.** Stop using the unit if its battery is swollen or its case is hot."),
        note("CAUTION", "**The jog at switch-on.** Keep your hands off the jog whenever the unit starts or restarts. The one exception "
             "is pushing it **straight in** to install firmware. Pushed to a side, it starts a different loader that can "
             "erase the unit's bootloader: send nothing to it (chapter 4)."),
        p("The unit sends only a very weak test signal while it measures. This is test firmware with no warranty. Do not rely on its "
          "readings where a wrong one could hurt someone or break equipment."),
    ]


def ch_quick() -> list[Flowable]:
    return [
        *h1("3  Quick start"),
        p("With DipStick installed, this takes you from switch-on to a first reading."),
        *steps("**Switch on**, hands off the jog. The main menu appears. If the picture is upside down for you, change "
               "**Settings > Screen**.",
               "**Open Calibrate** and pick the range that holds your band: HF all bands, VHF / UHF, LoRa / 33cm, or 1 to 3 GHz.",
               "**Screw on OPEN, SHORT and LOAD** in turn, pressing **MEASURE** for each. You do this once per range.",
               "**Press ANTENNA CHECK**, then **BAND**, and pick your band.",
               "**Connect the antenna to PORT 1** and wait for the sweep, about five seconds.",
               "**Read the big number.** Up to 1.5 is GOOD, up to 2 is OK. Below it, **SHORTEN** or **LENGTHEN** tells you what to change."),
        screens(("calibrate", "Pick a range"), ("cal-open", "Measure each part"), ("antenna-check", "Read the result")),
        note("TIP", "To choose with the jog: hold it **right** until LET GO shows, then let go. To go back, hold it **left** the same "
             "way. Or tap the screen. (In V0.1 there is no LET GO: a hold acts by itself.)"),
        p("No idea what the antenna is for? In V0.2, open **Antenna Guide > What is this antenna** instead (chapter 8)."),
    ]


def ch_install() -> list[Flowable]:
    return [
        *h1("4  Installing the firmware"),
        note("WARNING", "**On HW version 64-0.3.1, the stock firmware v1.4.10 may not start, with or without DipStick.** Two such units stay "
             "blank with it, one before any other firmware had been on it: it runs the processor at 264 MHz, above the chip's 240 MHz limit. "
             "Going back to v1.4.10 worked on a 64-0.3 unit. Before you install, note which stock version your unit shows and keep that file."),
        note("CAUTION", "**Coming from AetherVNA or MafiaVNA64?** DipStick saves in the same place and can overwrite their calibrations. "
             "Expect to calibrate again if you go back to one of them."),
        *h2("4.1  What you need"),
        *bullets("A LiteVNA 64, charged, and a USB cable that carries data.",
                 "A computer (Windows, Linux or macOS) with **Python 3** and pyserial: `python -m pip install pyserial`",
                 f"`LiteVNA64_DipStick-V0.1.bin` and `lv_flash.py` from the Releases page at {REPO.removeprefix('https://')}, or a V0.2 file you built (4.5).",
                 "The stock firmware for your unit, from Zeenko's LiteVNA page (zeenko.tech/litevna). Keep it."),
        *h2("4.2  Start the bootloader"),
        *steps("**Unplug every other analyzer.** All NanoVNA V2 types show the same USB id as this bootloader, and the script does not check the model.",
               "Switch the unit off and connect it to the computer.",
               "**Push the jog straight in**, not to a side, and switch on. The screen stays blank: that is right.",
               "Let go as soon as the computer shows a new serial port: `COM12` or similar on Windows, `/dev/ttyACM0` or similar on Linux."),
        *h2("4.3  Send V0.1"),
        p("In the folder with both files, with your own port name. The first line asks the unit what it is, the second is a rehearsal "
          "that sends nothing, and the third installs."),
        code("""
python lv_flash.py info  --port COM12
python lv_flash.py flash --port COM12 --file LiteVNA64_DipStick-V0.1.bin --dry-run
python lv_flash.py flash --port COM12 --file LiteVNA64_DipStick-V0.1.bin
"""),
        p("Compare the file's SHA-256 with `SHA256SUMS.txt` from the same page first: `Get-FileHash` in PowerShell, `sha256sum` on Linux, "
          "`shasum -a 256` on a Mac."),
        note("CAUTION", "**Hands off the jog while the unit restarts** after the file is sent, until the menu shows."),
        *h2("4.4  Send V0.2 or later"),
        p("Use the `lv_flash.py` that comes with the V0.2 source, in `LITEVNA64/`. It has two more commands, and refuses a file that has no "
          "checksum file beside it. Put your file's own name in place of `FILE.bin`."),
        code("""
python LITEVNA64/lv_flash.py check --file FILE.bin
python LITEVNA64/lv_flash.py --list
python LITEVNA64/lv_flash.py flash --port COM12 --file FILE.bin --dry-run
python LITEVNA64/lv_flash.py flash --port COM12 --file FILE.bin
"""),
        *bullets("`check` says what the file is and what the About screen must show once it runs. It needs no unit.",
                 "`--list` shows the serial ports. The bootloader is `04b4:0008`.",
                 "After the restart, open **Settings > About**. The line under the version must show the same build id that `check` printed."),
        note("WARNING", "If the list shows **`2e3c:df11`**, the jog was to one side at switch-on. **Send nothing.** Switch off, unplug USB, and "
             "start again at 4.2. That loader can erase the unit's bootloader."),
        *h2("4.5  Building it yourself"),
        p("You need git, a POSIX shell with awk, and `arm-none-eabi-gcc`. V0.2 is on the branch `antenna-guide`."),
        code(f"""
git clone -b antenna-guide {REPO}.git
cd LiteVNA64-DipStick
sh LITEVNA64/compile.sh
"""),
        p("The file and its checksum land in `LITEVNA64/build/`. `GUIDE=0 sh LITEVNA64/compile.sh` builds it without the Antenna Guide."),
        *h2("4.6  Going back to the stock firmware"),
        p("This is the same procedure with the stock file. The script from V0.2 sends a stock file only with `--allow-unknown`. "
          "It worked on a unit labelled 64-0.3 with the stock firmware v1.4.10, after DipStick had saved calibrations."),
        p("**On two units labelled 64-0.3.1 the stock firmware v1.4.10 does not start**: the screen stays blank, with nothing on USB. "
          "DipStick is not the cause; one of the two had never run anything else. That file sets the processor to 264 MHz, and the chip's "
          "limit is 240 MHz. With the clock changed to 240 MHz, as a test, it started on both. The owner of the second unit reports "
          "that older stock versions run there. `LITEVNA64/README.md` has the details. If you go back to stock, on any hardware "
          "version, please report how it went."),
    ]


def ch_around() -> list[Flowable]:
    return [
        *h1("5  Getting around"),
        *h2("5.1  The jog"),
        p("DipStick cannot read the jog being pushed in on this unit, so everything is done with left and right."),
        *table(["Action", "What it does"], [
            ["**Click** left or right", "Moves the highlight, the target, the frequency or the marker by one step"],
            ["**Hold right**, then let go", "Chooses: opens the row or presses the screen's main key"],
            ["**Hold left**, then let go", "Goes back one screen"],
        ], [1, 2.4]),
        p("When you hold, the keys along the bottom turn into a bar that says **LET GO** after about 0.6 seconds. Let go while it shows. If you "
          "keep holding for two seconds more, nothing happens, which is how you change your mind. In V0.1 a hold acts by itself after half a second."),
        screens(("let-go", "LET GO: release the jog now"), ("main-menu", "The main menu"), ("keypad", "Typing a frequency")),
        note("NOTE", "**Nothing is saved while the jog is held.** Let go of it before a calibration finishes."),
        *h2("5.2  Touch"),
        *bullets("Tap a row to open it. In the Antenna Guide the first tap highlights and the second one chooses.",
                 "Tap the keys along the bottom. The **last key on the right is the way out**: MENU or BACK. The yellow key is the main action.",
                 "Tap a title with a **?** for that screen's help page.",
                 "If taps land off, run **Settings > Touch calibration** with a fingernail or stylus."),
        *h2("5.3  The bar at the top"),
        p("From left to right: the DT badge, the screen's name, the band in use, the state of the calibration and the battery."),
        *table(["It shows", "Meaning"], [
            ["**CAL OK**", "A calibration you made covers this band"],
            ["**NO CAL** (orange)", "Nothing covers this band: do not trust the readings"],
            ["**75 Ω**", "The 75 Ω reference is on (Settings)"],
        ], [1, 2.4]),
        *h2("5.4  The main menu"),
        *table(["Row", "Use it to", "Chapter"], [
            ["Antenna Guide (V0.2)", "Find out what an unknown antenna is tuned for", "8"],
            ["Antenna Check", "See SWR, bandwidth and a trim hint on one band", "7"],
            ["Multi-band Scan", "See the best SWR on every band of a group", "9"],
            ["Tune Mode", "Watch one frequency live while you adjust", "10"],
            ["SWR Chart", "See the SWR curve with a marker", "11"],
            ["Cable Check", "Measure a coax: length, loss, faults", "12"],
            ["Saved Results", "Compare with an earlier reading", "13"],
            ["Calibrate", "Measure OPEN, SHORT and LOAD", "6"],
            ["Advanced", "Smith chart, R + jX chart, Coax Test", "11, 12"],
            ["Settings", "Theme, screen, jog, touch, reference, region", "14"],
        ], [1.15, 2.4, 0.55]),
    ]


def ch_cal() -> list[Flowable]:
    return [
        *h1("6  Calibration"),
        p("Calibrating tells the unit what its own ports and your cable look like, so it can take them out of the reading. "
          "**DipStick starts with no calibration at all.** Make one before you trust a number. It is kept when you switch off."),
        *h2("6.1  Ranges"),
        *table(["Range", "Covers", "Bands it makes ready"], [
            ["HF all bands", "1.5 to 31 MHz", "160m to 10m, CB"],
            ["VHF / UHF", "45 to 475 MHz", "6m, 2m, 1.25m, 70cm, LoRa 433, Airband, MURS, Marine, GMRS/FRS"],
            ["LoRa / 33cm", "800 to 1000 MHz", "33cm, LoRa 868, LoRa 915, ADS-B 978"],
            ["1 to 3 GHz", "1 to 3 GHz", "23cm, ADS-B 1090, 2.4 GHz"],
            ["This band only", "The band you picked", "That band. One of these is kept; a new one replaces it"],
        ], [1, 1.1, 2.4]),
        *h2("6.2  Step by step"),
        *steps("Fit the cable or adapter you will measure through, if any. **Calibrate at the point where the antenna connects.**",
               "Main menu > **Calibrate**. Pick a range and press **START**.",
               "Screw the **OPEN** on and press **MEASURE**. Keep it still until it says done.",
               "Swap in the **SHORT** and press MEASURE, then the **LOAD** and press MEASURE.",
               "The screen says **Calibrated** and lists the bands that are ready. **ANTENNA CHECK** takes you straight there."),
        screens(("cal-open", "Each part in turn"), ("cal-wrong-part", "A wrong part is caught"), ("cal-done", "Saved and ready")),
        note("NOTE", "Calibrate again whenever you change the cable or adapter between PORT 1 and the antenna."),
        *h2("6.3  When something looks wrong"),
        *table(["Message", "What to do"], [
            ["That reads like a LOAD (or an OPEN, or a SHORT)", "The wrong part is on, or it is loose. Fit the right one and press MEASURE AGAIN"],
            ["OPEN read like a LOAD", "Noticed at the SHORT step. Put the OPEN back on and press REDO OPEN"],
            ["IGNORE", "Accepts the reading anyway. Use it only if you are certain the right part is fitted"],
            ["No reading", "Nothing was measured. Press MEASURE AGAIN; if it stays, switch off and on"],
            ["Not saved", "The calibration works until you switch off. The screen says why: usually the jog was held. Press REDO and leave the jog alone"],
        ], [1.2, 2.2]),
    ]


def ch_check() -> list[Flowable]:
    return [
        *h1("7  Antenna Check"),
        p("The screen you will use most. It sweeps a little wider than the band, over and over, and reads the result for you. "
          "The first result takes about five seconds; until then it says **Sweeping...**"),
        screens(("bands", "BAND: pick a group, then a band"), ("antenna-check", "On target"), ("antenna-check-shorten", "Dip below target: shorten")),
        *h2("7.1  Reading the screen", room=3.4),
        *table(["On the screen", "What it means"], [
            ["**SWR AT TARGET**", "The big number: SWR where you will operate, with a rating and up to five squares"],
            ["**BEST SWR**", "The lowest SWR in the sweep, and where it is (the dip)"],
            ["**Z AT TARGET**", "The impedance there, R + jX, in ohms. 50 + j0 is perfect"],
            ["**2:1 WIDTH**", "How wide the SWR stays under 2. A > means it runs off the sweep"],
            ["**BAND EDGES**", "SWR at the bottom and the top of the band"],
            ["**TARGET**", "The frequency you aim for. Click the jog to nudge it, or tap it to type one"],
            ["**MODE**", "What you use the band for: BAND, CW, DIGITAL, SSB, AM, FM. Tap it, or hold right. TARGET moves to that part of the band plan for your region"],
            ["**Graph**", "SWR across the sweep. The band is shaded, the dashed line is 2:1, the white line marks the dip"],
        ], [1, 2.6]),
        *table(["SWR", "Rating", "In practice"], [
            ["up to 1.5", "**GOOD** (four or five squares)", "Leave it alone"],
            ["up to 2.0", "**OK** (three squares)", "Usable. Improve it if it is easy"],
            ["above 2.0", "**HIGH**", "Many radios reduce power. Adjust the antenna"],
        ], [0.8, 1.5, 2]),
        *h2("7.2  Trimming an antenna"),
        *steps("Put TARGET where you will operate: pick a MODE, or type the frequency.",
               "Read the hint. **SHORTEN**: the dip is too low, so the antenna is too long. **LENGTHEN**: it is too short. The percentage is a "
               "rough guide to how much.",
               "Press **SAVE**, so you can compare later.",
               "Change the length by **less than it says**, put your hands and tools well away, and read again.",
               "Repeat until it says **ON TARGET**."),
        note("TIP", "You can cut more off, but you cannot put it back. Fold the end over before you cut, where the antenna allows it."),
        p("ON TARGET with a high SWR means the length is right and something else is not: the feed point, a matching unit, the ground or radials, "
          "or something metal nearby."),
        *h2("7.3  Keys and messages", room=3),
        *table(["Key or message", "Meaning"], [
            ["Down and up arrows", "Previous and next band"],
            ["BAND / CLEAR", "The band list. While you compare, CLEAR takes the saved curve away"],
            ["SAVE / CAL", "Keeps the result. On a band with no calibration it is CAL, and opens Calibrate"],
            ["No load", "Nothing is connected, or a cable or connector is open"],
            ["NO DIP, FLAT", "The same SWR everywhere: a broadband antenna, a dummy load or very lossy coax"],
            ["NOT CALIBRATED", "The readings are rough. Press CAL"],
            ["No reading", "The measurement failed. Switch off and on"],
        ], [1, 2.4]),
    ]


def ch_guide() -> list[Flowable]:
    return [
        *h1("8  Antenna Guide (V0.2)"),
        p("For an antenna you know nothing about. It asks what you have, measures from 100 MHz to 6 GHz, and says what the antenna is tuned for."),
        note("CAUTION", "**This part is new.** On the one unit tried it makes its calibration and draws the graph, with a handful of readings so far. "
             "The limits it uses to decide are starting values, so check what it says against Antenna Check or another instrument. **Tune an antenna** is on the menu, but only says it is not in this build yet."),
        *h2("8.1  What is this antenna"),
        *steps("Main menu > **Antenna Guide > What is this antenna**. The first time, it asks whether you have the three calibration parts.",
               "**Look into the antenna's plug** and pick what you see (table below). It says when you need an adapter.",
               "**Pick its shape.** A small GPS puck on a cable cannot be tested: the amplifier in it hides the antenna.",
               "**The first time only, calibrate:** OPEN, SHORT, LOAD, then nothing on PORT 1. About three minutes. It is kept, and is separate from your "
               "own calibrations.",
               "**Screw the antenna on** and press **MEASURE**. Take your hands away during the countdown. The sweep takes about 15 seconds. Tap to stop it.",
               "**Read the graph.** Up to four dips get a number. The highlighted one is what the answer will be about (8.3). Click to pick another; hold right to look closer.",
               "Hold right again, or press **WHAT IS IT**, for the answer."),
        screens(("guide-connector", "The plug"), ("guide-graph", "The dips"), ("guide-closeup", "One dip, closer"), ("guide-verdict", "The answer"), width=1.5 * inch),
        *h2("8.2  Which plug is it?"),
        *table(["What you see", "Name", "What you need"], [
            ["PIN, loose nut", "SMA male", "Nothing: it fits PORT 1"],
            ["HOLE, loose nut", "RP-SMA male, common on WiFi and LoRa antennas", "RP-SMA female to SMA male adapter. It screws on without one, but **does not connect**"],
            ["HOLE, outside thread", "SMA female", "A coupler, SMA male to SMA male"],
            ["PIN, outside thread", "RP-SMA female", "RP-SMA male to SMA male adapter. **Never a plain coupler**: it presses pin against pin"],
            ["Something else", "BNC, N, PL-259, TV, U.FL", "An adapter from that plug to SMA male"],
        ], [1.05, 1.35, 2.1]),
        *h2("8.3  Which dip counts?"),
        p("Most antennas show several dips. **The lowest clear one is usually what the antenna was made for**; those far above it are often "
          "side effects, even where the SWR is better. So the guide highlights the lowest clear dip, unless another is very much deeper. "
          "If you know better, click to a different one before you go on."),
        *bullets("**A small antenna reads low near a table, metal or your hand.** Stand it up in free air and hold the unit by its far end.",
                 "**A dip a few per cent off its band is common.** The unit is small, and gives an antenna less metal to work against than the device it was made for.",
                 "**Only high dips are good, and the low one is poor?** Look into the plug again: without a pin that touches, an antenna can read like that (8.2)."),
        *h2("8.4  Answers"),
        *table(["It says", "Meaning"], [
            ["**TUNED FOR** 915 MHz", "The frequency, what usually uses it, and how sure it is: VERY LIKELY or LIKELY"],
            ["**WEAK DIP AT**", "The best spot found still sends more than a tenth back. A poor antenna, a wrong or loose adapter, or one made for 75 Ω"],
            ["**NO DIP FOUND**", "Nearly everything came back. It asks for one more reading with the antenna off, to tell why"],
            ["**NO CONTACT**", "It reads the same with the antenna on and off: a joint does not touch. Check the plug type first"],
            ["**NO CLEAR DIP**", "The best spot is too shallow to count"],
            ["**NO SINGLE DIP**", "It takes in signal over a wide range: a multi-band antenna or a long thin cable"],
            ["**READS AS A SHORT**", "Pin and shell are joined. Some antennas are built so; otherwise look for damage"],
            ["**READS AS A LOAD**", "Almost nothing comes back anywhere: a dummy load, an attenuator or a very long cable"],
            ["**IT IS THE CABLE**", "The pattern comes from a length of cable with its far end open or badly joined"],
            ["**BELOW 100 MHz**", "Its main dip is lower than the guide can see. Use Antenna Check"],
            ["**CALIBRATE AGAIN**", "The reading cannot be right with the stored guide calibration"],
            ["**STOPPED G-nn**", "The guide stopped the measurement itself. Press BACK and try once more; if it repeats, photograph it and report it"],
            ["**GUIDE STOPPED**", "It found a fault in itself. Let go of the jog and switch off and on"],
        ], [1.1, 2.5]),
        note("NOTE", "A good SWR shows where an antenna is **tuned**. It does not show how well it sends: a dummy load has a perfect SWR."),
    ]


def ch_multi_tune() -> list[Flowable]:
    return [
        *h1("9  Multi-band Scan"),
        p("Sweeps every band of a group, one after another, and lists the best SWR and its frequency in each. Made for fan dipoles, end-fed "
          "half-waves, verticals and other antennas for several bands."),
        *steps("Main menu > **Multi-band Scan**. It starts by itself.",
               "**GROUP** steps through HF, VHF / UHF, LoRa / ISM and Other services. **SCAN** runs it again.",
               "Choose a band to open it in Antenna Check."),
        *table(["On a row", "Meaning"], [
            ["1.20 · 14.203", "Best SWR, then its frequency in MHz. Green is 1.5 or less, orange is above 2"],
            ["HIGH", "No usable dip in that band"],
            ["NO CAL", "No calibration covers that band, so it was skipped"],
            ["no reading", "The measurement failed there"],
        ], [1, 2.4]),
        p("The jog is not read while a scan runs, so a hold can take a few seconds to show LET GO."),
        screens(("multi-band", "The best SWR on each band"), width=1.75 * inch),
        *h1("10  Tune Mode"),
        p("Measures one frequency over and over, so you can turn a tuner, slide a whip or adjust a matching network and watch. "
          "It updates about twice a second by the simulator's figures."),
        *steps("Pick the band in Antenna Check first: Tune Mode uses its calibration.",
               "Main menu > **Tune Mode**.",
               "Adjust, and watch the big SWR and the meter. The white line on the meter is the best you have had since you arrived."),
        screens(("tune", "One frequency, live"), width=1.75 * inch),
        *table(["Row or key", "Meaning"], [
            ["FREQUENCY, FREQ", "What is being measured. Tap to type a new one, then kHz or MHz. 50 kHz to 3 GHz"],
            ["STEP, - and +", "How far one click moves: 100 Hz, 1 kHz, 10 kHz, 100 kHz or 1 MHz. Hold right for the next step size"],
            ["IMPEDANCE", "R + jX in ohms"],
            ["SERIES L / C", "The coil or capacitor that the reactance equals, or resonant"],
            ["RETURN LOSS", "In dB. Higher is better: 10 dB is an SWR of about 2, 20 dB about 1.2"],
            ["|Z|  PHASE  Q", "The size of the impedance, its angle, and Q"],
        ], [1, 2.4]),
        note("WARNING", "Take the radio off the line before you adjust a tuner with this. Never key a transmitter into it."),
    ]


def ch_charts() -> list[Flowable]:
    return [
        *h1("11  Charts"),
        p("Three pictures of the band in use, with one marker. Its frequency, SWR, impedance and return loss stand at the top. "
          "SWR Chart is on the main menu; the other two are under **Advanced**."),
        screens(("chart-swr", "SWR"), ("chart-smith", "Smith"), ("chart-rx", "R + jX")),
        *table(["Chart", "How to read it"], [
            ["**SWR**", "Lower is better. The dashed line is 2:1 and the band is shaded"],
            ["**Smith**", "The centre is a perfect match, left is a short and right is open. Inside the green circle the SWR is under 2"],
            ["**R + jX**", "Resistance is yellow, reactance is white. The antenna is resonant where white crosses zero"],
        ], [0.7, 3]),
        *bullets("**Click** the jog, or tap the chart, to move the marker. Until you do, it sits on the dip.",
                 "**Hold right**, or press **CHART**, for the next chart. The arrow keys change band."),
    ]


def ch_cable() -> list[Flowable]:
    return [
        *h1("12  Cable Check and Coax Test"),
        *h2("12.1  Cable Check"),
        p("Measures a coax from one end: how long it is, how much it loses, and whether its far end is open or shorted. It needs the HF "
          "calibration, and the VHF/UHF one for short cables and VHF loss."),
        *steps("Connect the coax to PORT 1. **Leave the far end open, with nothing on it.**",
               "Main menu > **Cable Check**. Press **COAX** and pick your type, or **CUSTOM** to type the velocity factor from its data sheet.",
               "Press **MEASURE**. **FT / M** changes the units, and **TABLE** shows the loss on every band."),
        screens(("cable-check", "Length and loss"), ("cable-loss", "Loss on every band"), ("coax-test", "Coax Test result")),
        *table(["Coax", "Velocity factor", "Coax", "Velocity factor", "Coax", "Velocity factor"], [
            ["RG-58", "0.66", "LMR-240", "0.84", "RG-316", "0.69"],
            ["RG-8X", "0.78", "LMR-400", "0.85", "RG-6", "0.85"],
            ["RG-213", "0.66", "RG-174", "0.66", "RG-59", "0.66"],
        ], [1, 1.2, 1, 1.2, 1, 1.2]),
        *table(["It says", "Meaning"], [
            ["OPEN END", "The big number is the cable's length"],
            ["SHORT", "The big number is the **distance to the short**. If the far end should be open, look there for a crushed or wet spot"],
            ["Far end loaded", "Something is still connected there. Take it off"],
            ["Too long", "More than this sweep can follow. Measure it in sections"],
            ["Needs a calibration first", "Calibrate HF, and VHF / UHF for short cables"],
        ], [1, 2.6]),
        p("The loss is one way, through the whole cable. 3 dB is half your power."),
        *h2("12.2  Coax Test"),
        p("Under **Advanced**. Measures a cable's impedance (Z0), and its velocity factor if you know how long it really is. Good for "
          "unmarked coax and home-made line."),
        *steps("Set the real length with the jog or - and +. Leave it at 0 to skip the velocity factor. Press **NEXT**.",
               "With the far end **open**, press MEASURE.",
               "Put a **short** on the far end and press MEASURE.",
               "Read the result. **USE VF** saves the velocity factor as Cable Check's custom one."),
        p("**Couldn't tell** means the cable is too short or too long for a clean reading, or a connector is bad. A velocity factor below 0.30 or "
          "above 1.00 means the length you gave is probably wrong."),
    ]


def ch_saved_settings() -> list[Flowable]:
    return [
        *h1("13  Saved Results"),
        p("Keeps the newest ten results from Antenna Check, so you can see what a trim, a storm or new coax changed. They stay when you switch off."),
        *steps("In Antenna Check, press **SAVE**.",
               "Later: main menu > **Saved Results**, choose one and press **COMPARE**. Its curve is drawn thin under the live one, with what it was.",
               "Press **CLEAR** to take it away. **DELETE**, pressed twice, removes a result."),
        screens(("saved", "The list"), ("antenna-check-compare", "Compared with a live sweep"), width=1.75 * inch),
        *h1("14  Settings"),
        p("Choose a row, or press **CHANGE**, to step to its next value. A change is saved at once, unless the jog is held."),
        *table(["Setting", "Values", "Notes"], [
            ["Theme", "DT, NIGHT, DAY, PHOSPHOR, CB SAFE", "NIGHT is red, for eyes used to the dark. DAY is for sunlight. CB SAFE is for colour blindness"],
            ["Screen", "Normal, Flipped", "Turns the picture round. The jog's directions follow the picture"],
            ["Jog direction", "Normal, Reversed", "Swaps the two clicks. Holds stay as they are"],
            ["Touch calibration", "3 crosses", "Touch each cross with a fingernail or stylus, lifting fully in between. The jog cancels it"],
            ["Reference", "50 Ω, 75 Ω", "75 Ω for TV coax and 75 Ω antennas. Still calibrate with the 50 Ω LOAD"],
            ["ITU region", "Region 1, 2, 3", "Band edges and MODE targets. 1 is Europe and Africa, 2 the Americas, 3 Asia-Pacific"],
            ["Firmware update", "from a computer", "Shows how (chapter 4)"],
            ["About", "", "Version, build id and credits"],
        ], [0.95, 1.2, 2.3]),
        screens(("theme-day", "DAY"), ("theme-night", "NIGHT"), ("theme-phosphor", "PHOSPHOR"), ("theme-cb-safe", "CB SAFE"), width=1.4 * inch),
        p("There is no brightness setting and no SD card backup on this unit yet."),
    ]


def ch_trouble() -> list[Flowable]:
    return [
        *h1("15  Troubleshooting"),
        *h2("15.1  Starting and USB"),
        *table(["What you see", "What to do"], [
            ["Blank screen at switch-on", "The jog may have been touched. Switch off, unplug USB, and switch on with your hands off it"],
            ["Blank for a second or two, plugged into a computer", "Normal: it waits up to three seconds for the computer"],
            ["Goes blank about ten seconds after plugging in", "The computer saw the unit but did not set up its port, so the unit went to its bootloader. Switch off and on"],
            ["Picture stands still on a charger or power bank", "Unplug it"],
            ["It keeps restarting", "After two failed starts it goes to the bootloader by itself. Install the firmware again (chapter 4)"],
            ["**No reference clock**", "It stopped before measuring anything. Switch off and on. If it comes back every time, install the firmware again"],
            ["**Signal source does not answer**", "Switch off and on. Do not trust a reading while it shows"],
            ["The serial port will not open in Windows", "A known fault, and only the USB console needs it. Installing firmware does not"],
            ["`lv_flash.py` refuses the port", "The unit is not in its bootloader, or another analyzer is plugged in. Start again at 4.2"],
            ["`lv_flash.py` refuses a V0.2 file for its checksum", "Keep the `.sha256` file beside the `.bin`. If they do not match, get or build the file again"],
        ], [1.25, 2.2]),
        *h2("15.2  Measuring"),
        *table(["What you see", "What to do"], [
            ["NO CAL", "Calibrate the range that holds this band (chapter 6)"],
            ["SWR looks wrong after a change of cable", "Calibrate again at the new connection"],
            ["LOAD does not read close to 1.0 after calibrating", "A part was loose or swapped. Calibrate again, finger-tight"],
            ["Readings move when you touch the cable", "The cable acts as part of the antenna. Add a choke, or keep the cable and your hands where they will be in use"],
            ["No dip where you expect one", "Try the bands next to it, or Multi-band Scan. Check that the plug really connects (8.2)"],
            ["No reading", "Switch off and on. If it comes back, report the band and the screen"],
            ["Cable length is a little off", "The velocity factor differs from the typical one. Use CUSTOM, or measure a known length with Coax Test"],
        ], [1.25, 2.2]),
        *h2("15.3  Jog, touch and picture"),
        *table(["What you see", "What to do"], [
            ["A hold does nothing", "Let go **while LET GO shows**. After two seconds it is cancelled"],
            ["Taps land off", "Settings > Touch calibration. Use a fingernail, not a fingertip"],
            ["Upside down", "Settings > Screen"],
            ["Clicks go the wrong way", "Settings > Jog direction"],
            ["A setting came back as it was", "The jog was held when it changed. Change it again and let go"],
        ], [1.25, 2.2]),
        *h2("15.4  Reporting a problem"),
        p(f"Report LiteVNA 64 problems at {REPO.removeprefix('https://')}/issues, not to Zeenko or the DipStick project. Say what Settings > About shows, the "
          "HW version on the back label, the band, what was on PORT 1, and the steps. Add a photo of the screen."),
    ]


def ch_reference() -> list[Flowable]:
    return [
        *h1("16  Reference"),
        *h2("16.1  Controls by screen"),
        *table(["Screen", "Click", "Hold right", "Hold left"], [
            ["Lists and menus", "Move", "Open", "Back"],
            ["Antenna Check", "Move the target", "Next MODE", "Main menu"],
            ["Tune Mode", "Move the frequency", "Next step size", "Main menu"],
            ["Charts", "Move the marker", "Next chart", "Back"],
            ["Cable Check", "Coax type", "Measure", "Main menu"],
            ["Calibration step", "Nothing", "Measure", "Back"],
            ["Typing a frequency", "Nothing", "Enter as MHz", "Back, unchanged"],
            ["Antenna Guide", "Move", "Choose, measure", "Back"],
        ], [1.2, 1.2, 1.2, 1.2]),
        *h2("16.2  Bands (Region 2 edges, MHz)"),
        *table(["Band", "From - to", "Band", "From - to", "Band", "From - to"], [
            ["160m", "1.8 - 2.0", "6m", "50 - 54", "LoRa 868", "863 - 870"],
            ["80m", "3.5 - 4.0", "2m", "144 - 148", "LoRa 915", "902 - 928"],
            ["60m", "5.3305 - 5.4065", "1.25m", "222 - 225", "Airband", "118 - 137"],
            ["40m", "7.0 - 7.3", "70cm", "420 - 450", "MURS", "151.82 - 154.6"],
            ["30m", "10.1 - 10.15", "33cm", "902 - 928", "Marine", "156 - 162.025"],
            ["20m", "14.0 - 14.35", "23cm", "1240 - 1300", "GMRS/FRS", "462.55 - 467.725"],
            ["17m", "18.068 - 18.168", "LoRa 433", "433.05 - 434.79", "CB", "26.965 - 27.405"],
            ["15m", "21.0 - 21.45", "", "", "ADS-B 978", "968 - 988"],
            ["12m", "24.89 - 24.99", "", "", "ADS-B 1090", "1080 - 1100"],
            ["10m", "28.0 - 29.7", "", "", "2.4 GHz (V0.2)", "2400 - 2500"],
        ], [0.7, 1.2, 0.75, 1.2, 1.1, 1.25]),
        p("Regions 1 and 3 differ on some of 160m, 80m, 60m, 40m, 6m, 2m and 70cm. These are limits for measuring, not permission to transmit. "
          "The ADS-B limits are wider than the signal, so the dip can be seen."),
        *h2("16.3  Facts and figures"),
        *table(["Item", "Value"], [
            ["Measures", "Reflection (S11) on PORT 1. PORT 2 is not used"],
            ["Frequencies", "50 kHz to 3 GHz; Antenna Guide 100 MHz to 6 GHz"],
            ["Points in a sweep", "201; 51 per band in Multi-band Scan; 767 in the Antenna Guide"],
            ["Time for a sweep", "4 to 5 seconds for 201 points (worked out, not timed on a unit)"],
            ["Kept when switched off", "Four range calibrations and one for a single band, ten results, settings, and one guide calibration"],
            ["PC programs", "Only the USB console below. NanoVNA-Saver and similar programs are not supported"],
        ], [1, 2.6]),
        *h2("16.4  USB console"),
        p("A serial terminal at the unit's port, from Linux or macOS. It does not open from Windows 11."),
        *table(["Command", "What it does"], [
            ["`help`, `version`", "Lists the commands; says which build runs"],
            ["`capture`", "Sends the screen as text. AetherVNA's `host/screenshot.py` turns it into a picture"],
            ["`reset`, `bootloader`", "Restarts; restarts into the bootloader. Hands off the jog"],
            ["`erase`", "**Deletes every calibration, result and setting.** In V0.2 nothing is saved after it until you switch off and on"],
        ], [1, 2.6]),
        *h2("16.5  Words"),
        *table(["Word", "Meaning"], [
            ["SWR", "How well the antenna matches. 1.0 is perfect; higher means more signal comes back"],
            ["Dip", "The frequency where the SWR is lowest: what the antenna is tuned for"],
            ["Resonance", "Where the reactance is zero. Often, but not always, at the dip"],
            ["Impedance, R + jX", "Resistance and reactance, in ohms. + means it acts as a coil, - as a capacitor"],
            ["Return loss", "How much weaker the returned signal is, in dB"],
            ["Velocity factor (VF)", "How fast a signal travels in a cable, compared with light"],
            ["Bootloader", "The small program by Zeenko that takes new firmware. DipStick never writes over it"],
        ], [1, 2.6]),
    ]


def ch_licence() -> list[Flowable]:
    return [
        *h1("17  Licence and credits"),
        p("DipStick for the LiteVNA 64 is free software under the **GNU General Public License, version 3 or later**, and comes with **no warranty**. "
          "You may use, study, share and change it. If you pass it on, pass on the source and the same rights. This guide is part of it and "
          "under the same licence."),
        p(f"The source is at {REPO.removeprefix('https://')}, with the full licence in `LICENSE`."),
        *bullets("**DipStick** by HamRadioDude (Dude Tested) and its contributors. Parts of this guide follow the DipStick User Manual.",
                 "**NanoVNA-D** by DiSlord, from the original **NanoVNA** by edy555.",
                 "**AetherVNA**, the hardware layer. Copyright (C) 2026 the AetherSDR project.",
                 "**LiteVNA 64 port:** modified from DipStick by Erik Salo, starting 2026-12-12.",
                 "**Screen text:** made from Atkinson Hyperlegible, Copyright 2020 Braille Institute of America (SIL Open Font License 1.1), and DejaVu "
                 "Sans for the ohm sign. See `vna_modules/FONTS-LICENSE.md`. This guide is set in DejaVu Sans.",
                 "**Preset ideas** from NanoAnalyzer by pcpackrat. ADS-B bands from chevybowtie."),
        p("Erik's Guided Edition is not an official DipStick release, and it is not affiliated with Zeenko. "
          "Product names belong to their owners."),
    ]


def build(out: Path) -> None:
    story: list[Flowable] = [Spacer(1, 1), *contents()]
    for chapter in (ch_about, ch_safety, ch_quick, ch_install, ch_around, ch_cal, ch_check, ch_guide, ch_multi_tune,
                    ch_charts, ch_cable, ch_saved_settings, ch_trouble, ch_reference, ch_licence):
        story += chapter()
    Guide(out).multiBuild(story)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, default=ROOT / "doc" / "DipStick-LiteVNA64-Users-Guide.pdf")
    parser.add_argument("--font-dir", type=Path)
    parser.add_argument("--dry-run", action="store_true", help="check fonts and pictures, write nothing")
    args = parser.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(message)s")

    fonts = find_fonts(args.font_dir)
    used = set(re.findall(r'\(\(?"([a-z-]{4,})", "', Path(__file__).read_text(encoding="utf-8")))
    missing = sorted(n for n in used if not (PICTURES / f"{n}.png").is_file())
    if missing:
        LOG.error("pictures missing in %s: %s", PICTURES, ", ".join(missing))
        return 1
    LOG.info("fonts: %s; pictures: %d", fonts, len(used))
    if args.dry_run:
        LOG.info("dry run: would write %s", args.out)
        return 0
    register_fonts(fonts)
    build(args.out)
    LOG.info("wrote %s (%d KB)", args.out, args.out.stat().st_size // 1024)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

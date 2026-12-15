#!/usr/bin/env python3
# Contact sheets of the Antenna Guide, for reading every screen side by side.
#
# The guide's simulator (lv_sim_guide, built and run by check_lv.sh) saves each
# screen as out_lv/NAME.ppm and lists them in out_lv/guide_sheets.txt: the
# sheet a screen goes on, its name (the plan's screen id first) and one line on
# how it is reached. This script lays them out as PNG pages in
# out_lv/sheets/, eight screens to a page at full size (guide_SHEET_NN.png),
# each tile with its name and that line, each page with the build string. Pages
# of an earlier run that this one does not write again are removed.
# From anywhere, after check_lv.sh:
#   python tools/sim/lv_sheets.py            (--dry-run lists what it would write)
# Needs Pillow, except with --dry-run, which only checks the list: all six
# sheets are in it and every screen it names was saved (check_lv.sh runs that).
# Every figure on these screens is made up in the simulator.
#
# GPL v3 or later, same as NanoVNA-D.
from __future__ import annotations

import argparse
import logging
import sys
import textwrap
from dataclasses import dataclass
from pathlib import Path

log = logging.getLogger("lv_sheets")

TILE_W, TILE_H = 320, 480
PAD = 14
CAPTION_H = 46
HEADER_H = 58
COLUMNS = 4
PER_PAGE = 8
PAPER = (244, 244, 240)
INK = (20, 20, 20)
FAINT = (95, 95, 95)

TITLES = {
    "home": "Main menu and the guide's first screen, in all five themes",
    "identify": "What is this antenna: the flow",
    "identify_outcomes": "What is this antenna: every outcome",
    "tune": "Tune an antenna: the flow",
    "tune_outcomes": "Tune an antenna: every outcome",
    "stops": "Stops, refusals, banners and the help page",
}


@dataclass(frozen=True)
class Tile:
    name: str
    how: str


def read_list(path: Path) -> tuple[str, str, dict[str, list[Tile]]]:
    """The build string, the note for every sheet, and the tiles of each sheet in order."""
    build, note = "?", ""
    sheets: dict[str, list[Tile]] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        parts = line.split("\t")
        if len(parts) != 3:
            raise ValueError(f"{path}: not three fields: {line!r}")
        if parts[0] == "build":
            build, note = parts[1], parts[2]
        else:
            sheets.setdefault(parts[0], []).append(Tile(parts[1], parts[2]))
    return build, note, sheets


def load_font(size: int, bold: bool = False):
    from PIL import ImageFont

    names = ["DejaVuSans-Bold.ttf", "arialbd.ttf"] if bold else ["DejaVuSans.ttf", "arial.ttf"]
    for name in names:
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            continue
    return ImageFont.load_default()


def page_size(tiles: list[Tile]) -> tuple[int, int]:
    rows = (len(tiles) + COLUMNS - 1) // COLUMNS
    return PAD + COLUMNS * (TILE_W + PAD), HEADER_H + rows * (TILE_H + CAPTION_H + PAD) + PAD


def pages_of(tiles: list[Tile]) -> list[list[Tile]]:
    return [tiles[i : i + PER_PAGE] for i in range(0, len(tiles), PER_PAGE)]


def make_page(title: str, tiles: list[Tile], build: str, note: str, shots: Path, target: Path) -> None:
    from PIL import Image, ImageDraw

    width, height = page_size(tiles)
    image = Image.new("RGB", (width, height), PAPER)
    draw = ImageDraw.Draw(image)
    head, body, small = load_font(20, bold=True), load_font(13, bold=True), load_font(12)
    draw.text((PAD, 8), f"Antenna Guide - {title}", font=head, fill=INK)
    draw.text((PAD, 34), f"Build {build} in the simulator. {note}", font=small, fill=FAINT)
    for i, tile in enumerate(tiles):
        x = PAD + (i % COLUMNS) * (TILE_W + PAD)
        y = HEADER_H + (i // COLUMNS) * (TILE_H + CAPTION_H + PAD)
        draw.text((x, y), tile.name, font=body, fill=INK)
        for k, text in enumerate(textwrap.wrap(tile.how, 54)[:2]):
            draw.text((x, y + 16 + 14 * k), text, font=small, fill=FAINT)
        with Image.open(shots / f"{tile.name}.ppm") as shot:
            image.paste(shot.convert("RGB"), (x, y + CAPTION_H))
    image.save(target)
    log.info("wrote %s: %d screens", target, len(tiles))


def have_pillow() -> bool:
    try:
        import PIL  # noqa: F401
    except ImportError:
        return False
    return True


def main() -> int:
    here = Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(description="Contact sheets of the Antenna Guide's screens")
    parser.add_argument("--shots", type=Path, default=here / "out_lv", help="folder with the screenshots and guide_sheets.txt")
    parser.add_argument("--out", type=Path, default=None, help="folder for the sheets (default: SHOTS/sheets)")
    parser.add_argument("--dry-run", action="store_true", help="say what would be written, write nothing")
    args = parser.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(message)s")
    out = args.out or args.shots / "sheets"
    listing = args.shots / "guide_sheets.txt"
    if not listing.is_file():
        log.error("%s is not there: run tools/sim/check_lv.sh first", listing)
        return 1
    try:
        build, note, sheets = read_list(listing)
    except ValueError as err:
        log.error("%s", err)
        return 1
    missing = [t.name for tiles in sheets.values() for t in tiles if not (args.shots / f"{t.name}.ppm").is_file()]
    if missing:
        log.error("%d screenshots are listed but not there, first %s", len(missing), missing[0])
        return 1
    absent = [sheet for sheet in TITLES if sheet not in sheets]
    if absent:
        log.error("%s has no screen for the sheet(s): %s", listing, ", ".join(absent))
        return 1
    if not args.dry_run and not have_pillow():
        log.error("Pillow is needed to write the sheets (python -m pip install pillow); --dry-run only checks the list")
        return 1
    if not args.dry_run:
        out.mkdir(parents=True, exist_ok=True)
    written: set[Path] = set()
    for sheet, tiles in sheets.items():
        pages = pages_of(tiles)
        for number, page in enumerate(pages, start=1):
            target = out / f"guide_{sheet}_{number:02d}.png"
            title = f"{TITLES.get(sheet, sheet)} ({number} of {len(pages)})"
            written.add(target)
            if args.dry_run:
                log.info("would write %s: %d screens, %d x %d", target, len(page), *page_size(page))
            else:
                make_page(title, page, build, note, args.shots, target)
    if not args.dry_run:
        for stale in sorted(set(out.glob("guide_*.png")) - written):
            stale.unlink()
            log.info("removed %s, a page of an earlier run", stale)
    log.info("%d sheets on %d pages, %d screens, build %s", len(sheets), len(written), sum(len(t) for t in sheets.values()), build)
    return 0


if __name__ == "__main__":
    sys.exit(main())

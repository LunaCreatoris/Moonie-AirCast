"""The embedded fonts draw every character of every translation of the ui module.

The screens use only the embedded fonts (Ms Madi, Bricolage Grotesque, Nunito Sans and IBM Plex Mono,
ui/src/res/font). A character a font lacks is drawn by a system fallback font, or as an empty box, so every
character of the default strings and of every locale of config/locales.txt must be in every embedded font: a string
may end up in any of them (titles in Ms Madi, text in Bricolage, button labels in Nunito Sans, values and codes in
Plex Mono). A missing glyph needs a wider font source in assets/fonts (it is an asset: ask for it).
"""

from __future__ import annotations

import re
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path

from fontTools.ttLib import TTFont

ROOT = Path(__file__).resolve().parents[3]
RES = ROOT / "ui" / "src" / "res"

# Android string escapes: \uXXXX, then \n \t and an escaped character (\' \" \\ \@ \?).
UNICODE_ESCAPE = re.compile(r"\\u([0-9a-fA-F]{4})")
OTHER_ESCAPE = re.compile(r"\\(.)")
PLACEHOLDER = re.compile(r"%(?:\d+\$)?[-#+ 0,(]*\d*(?:\.\d+)?[a-zA-Z]")


def listed_qualifiers() -> list[tuple[str, str]]:
    """The (tag, qualifier) pairs of config/locales.txt (scripts/strings_check.py checks its format)."""
    pairs = []
    for line in (ROOT / "config" / "locales.txt").read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            tag, qualifier = line.split()
            pairs.append((tag, qualifier))
    return pairs


def drawn_text(raw: str) -> str:
    """What a string resource draws: escapes decoded, placeholders and white space left out."""
    text = UNICODE_ESCAPE.sub(lambda m: chr(int(m.group(1), 16)), raw)
    text = OTHER_ESCAPE.sub(lambda m: "" if m.group(1) in "nt" else m.group(1), text)
    text = PLACEHOLDER.sub("", text.replace("%%", "\0")).replace("\0", "%")
    return "".join(c for c in text if not c.isspace() and c != '"')


def characters(folder: Path) -> dict[str, str]:
    """Every character the strings of a values folder draw -> the first string name that uses it."""
    found: dict[str, str] = {}
    for file in sorted(folder.glob("*.xml")):
        for element in ET.parse(file).getroot().iter():
            if element.tag not in ("string", "item") or element.get("translatable") == "false":
                continue
            for char in drawn_text("".join(element.itertext())):
                found.setdefault(char, element.get("name") or element.get("quantity") or "?")
    return found


class FontCoverageTest(unittest.TestCase):
    def setUp(self) -> None:
        self.fonts = {f.name: set(TTFont(f).getBestCmap()) for f in sorted((RES / "font").glob("*.ttf"))}
        self.assertTrue(self.fonts, "no font in ui/src/res/font")

    def assertCovered(self, label: str, folder: Path) -> None:
        used = characters(folder)
        for font, cmap in self.fonts.items():
            missing = {c: name for c, name in used.items() if ord(c) not in cmap}
            listing = ", ".join(f"{c!r} U+{ord(c):04X} ({name})" for c, name in sorted(missing.items()))
            self.assertEqual({}, missing, f"{label}: {font} has no glyph for {listing}")

    def test_the_default_strings_are_covered(self) -> None:
        self.assertCovered("values", RES / "values")

    def test_every_listed_locale_is_covered(self) -> None:
        for tag, qualifier in listed_qualifiers():
            folder = RES / f"values-{qualifier}"
            with self.subTest(locale=tag):
                self.assertTrue(folder.is_dir(), f"{folder} is missing (scripts/strings_check.py)")
                self.assertCovered(tag, folder)

    def test_drawn_text_decodes_escapes_and_drops_placeholders(self) -> None:
        self.assertEqual("Can'tx·", drawn_text("Can\\'t %1$s x\\u00b7\\n"))
        self.assertEqual("50%off", drawn_text("50%% off"))


if __name__ == "__main__":
    unittest.main()

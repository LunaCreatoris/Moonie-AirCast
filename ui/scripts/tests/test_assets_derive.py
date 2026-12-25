"""Tests of ui/scripts/assets_derive.py: the derived assets exist, are up to date and are reproducible."""

from __future__ import annotations

import hashlib
import json
import struct
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zlib
from pathlib import Path
from io import BytesIO

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import assets_derive as derive  # noqa: E402
import segno  # noqa: E402
from fontTools.ttLib import TTFont  # noqa: E402

ROOT = Path(__file__).resolve().parents[3]
RES = ROOT / "ui" / "src" / "res"
A = "{http://schemas.android.com/apk/res/android}"

# Characters the screens print: ASCII plus the separators and signs the mockups use.
REQUIRED_CHARS = [chr(c) for c in range(0x20, 0x7F)] + ["\u00b7", "\u00d7"]


def copy_sources(root: Path) -> None:
    """Copies every source of the derivation (fonts, mark, photo) under [root], as in the repository."""
    for rel in ("assets/fonts", "assets/marks"):
        (root / rel).mkdir(parents=True)
        for f in (ROOT / rel).iterdir():
            (root / rel / f.name).write_bytes(f.read_bytes())
    photo = root.joinpath(*derive.PHOTO_SOURCE.split("/"))
    photo.write_bytes(ROOT.joinpath(*derive.PHOTO_SOURCE.split("/")).read_bytes())


class DerivedAssetsTest(unittest.TestCase):
    def test_committed_outputs_are_up_to_date(self) -> None:
        self.assertEqual(0, derive.main(["--root", str(ROOT), "--check"]))

    def test_two_runs_give_the_same_bytes(self) -> None:
        first = derive.outputs(ROOT)
        second = derive.outputs(ROOT)
        self.assertEqual(sorted(first), sorted(second))
        for path in first:
            self.assertEqual(first[path], second[path], path.name)

    def test_every_output_exists(self) -> None:
        expected = [
            "font/ms_madi_regular.ttf", "font/bricolage_text.ttf", "font/bricolage_name.ttf",
            "font/bricolage_subhead.ttf", "font/nunito_sans_label.ttf", "font/ibm_plex_mono_medium.ttf",
            "drawable/aircast_mark.xml", "drawable/aircast_banner.xml", "drawable/aircast_source_qr.xml",
            "drawable/aircast_release_qr.xml",
            "drawable-nodpi/aircast_home_moon.png",
        ]
        self.assertEqual(sorted(RES / e for e in expected), sorted(derive.outputs(ROOT)))
        for e in expected:
            self.assertTrue((RES / e).is_file(), e)

    def test_check_reports_a_stale_file(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            copy_sources(root)
            self.assertEqual(1, derive.main(["--root", str(root), "--check"]))
            self.assertEqual(0, derive.main(["--root", str(root)]))
            self.assertEqual(0, derive.main(["--root", str(root), "--check"]))
            mark = root / "ui/src/res/drawable/aircast_mark.xml"
            mark.write_bytes(mark.read_bytes() + b"\n")
            self.assertEqual(1, derive.main(["--root", str(root), "--check"]))

    def test_a_font_left_behind_is_reported_then_removed(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            copy_sources(root)
            self.assertEqual(0, derive.main(["--root", str(root)]))
            old = root / "ui/src/res/font/manrope_medium.ttf"
            old.write_bytes(b"old font")
            self.assertEqual(1, derive.main(["--root", str(root), "--check"]))
            self.assertEqual(0, derive.main(["--root", str(root)]))
            self.assertFalse(old.exists())
            self.assertEqual(0, derive.main(["--root", str(root), "--check"]))

    def test_fonts_are_truetype_with_the_right_weights_and_glyphs(self) -> None:
        weights = {
            "ms_madi_regular.ttf": 400, "bricolage_text.ttf": 460, "bricolage_name.ttf": 600,
            "bricolage_subhead.ttf": 650, "nunito_sans_label.ttf": 460, "ibm_plex_mono_medium.ttf": 500,
        }
        self.assertEqual(sorted(weights), sorted(f.name for f in (RES / "font").iterdir() if f.is_file()))
        for name, weight in weights.items():
            data = (RES / "font" / name).read_bytes()
            self.assertIn(data[:4], (b"\x00\x01\x00\x00", b"true"), name)
            font = TTFont(BytesIO(data))
            self.assertIsNone(font.flavor, name)
            self.assertEqual(weight, font["OS/2"].usWeightClass, name)
            # Static instances only: no variation table is left for a renderer to interpolate.
            for table in ("fvar", "gvar", "HVAR", "MVAR", "avar"):
                self.assertNotIn(table, font, f"{name} keeps {table}")
            cmap = font.getBestCmap()
            missing = [c for c in REQUIRED_CHARS if ord(c) not in cmap]
            self.assertEqual([], missing, name)

    def test_mark_is_a_vector_of_the_svg_shapes(self) -> None:
        root = ET.parse(RES / "drawable/aircast_mark.xml").getroot()
        self.assertEqual("vector", root.tag)
        self.assertEqual("34", root.get(A + "viewportWidth"))
        _, shapes = derive.svg_paths(ROOT / derive.MARK_SOURCE)
        paths = root.findall(".//path")
        self.assertEqual([s["d"] for s in shapes], [p.get(A + "pathData") for p in paths])
        self.assertEqual([s.get("fill") for s in shapes], [p.get(A + "fillColor") for p in paths])

    def test_the_mark_source_is_the_repaired_aircast_mark(self) -> None:
        self.assertEqual("assets/marks/moonie-mark-aircast.svg", derive.MARK_SOURCE)
        self.assertTrue((ROOT / derive.MARK_SOURCE).is_file())
        # The old mark drew a stray diagonal stroke inside its AirPlay glyph: it is gone, with every use of it.
        self.assertFalse((ROOT / "assets/marks/moonie-mark-custom.svg").exists())
        for name in ("aircast_mark.xml", "aircast_banner.xml"):
            text = (RES / "drawable" / name).read_text(encoding="utf-8")
            self.assertIn("assets/marks/moonie-mark-aircast.svg", text, name)
            self.assertNotIn("moonie-mark-custom", text, name)

    def test_the_mark_halo_polygon_is_drawn_exactly(self) -> None:
        _, shapes = derive.svg_paths(ROOT / derive.MARK_SOURCE)
        halo = (
            "M22.35,24.04L22.5,23.62L22.83,23.33L31.47,23.23L31.9,23.41L32.16,23.73L32.25,29.61"
            "L32.1,30.03L30,31.77L24.6,31.77L22.63,30.18L22.39,29.79Z"
        )
        self.assertEqual(4, len(shapes))
        self.assertEqual(halo, shapes[2]["d"])
        self.assertEqual(
            {"fill": "#151821", "stroke": "#151821", "stroke-width": "3", "stroke-linejoin": "round",
             "stroke-linecap": "round"},
            {k: v for k, v in shapes[2].items() if k != "d"},
        )
        mark = ET.parse(RES / "drawable/aircast_mark.xml").getroot().findall(".//path")[2]
        self.assertEqual(halo, mark.get(A + "pathData"))
        self.assertEqual(("#151821", "#151821", "3", "round", "round"), tuple(mark.get(A + k) for k in (
            "fillColor", "strokeColor", "strokeWidth", "strokeLineJoin", "strokeLineCap")))
        banner = ET.parse(RES / "drawable/aircast_banner.xml").getroot().findall(".//group/path")
        self.assertEqual([s["d"] for s in shapes], [p.get(A + "pathData") for p in banner])

    def test_banner_is_320_by_180_px_at_xhdpi_on_the_ground_colour(self) -> None:
        root = ET.parse(RES / "drawable/aircast_banner.xml").getroot()
        self.assertEqual(("160dp", "90dp"), (root.get(A + "width"), root.get(A + "height")))
        self.assertEqual(("320", "180"), (root.get(A + "viewportWidth"), root.get(A + "viewportHeight")))
        paths = root.findall(".//path")
        self.assertEqual("#0b0b0c", paths[0].get(A + "fillColor"))
        self.assertEqual("#ededea", paths[-1].get(A + "fillColor"))

    def test_banner_text_is_bricolage_600_and_fits_the_banner(self) -> None:
        font = ROOT / "assets/fonts" / derive.BANNER_FONT
        self.assertEqual("bricolage-grotesque-variable.woff2", derive.BANNER_FONT)
        self.assertEqual({"wght": 600, "opsz": 24}, derive.BANNER_AXES)
        self.assertLess(derive.text_width(font, derive.BANNER_TEXT, 30, derive.BANNER_AXES), 280)
        text = (RES / "drawable/aircast_banner.xml").read_text(encoding="utf-8")
        self.assertIn("assets/fonts/bricolage-grotesque-variable.woff2 at weight 600", text)

    def test_axis_values_are_refused_on_a_static_font_and_must_pin_every_axis(self) -> None:
        fonts = ROOT / "assets/fonts"
        with self.assertRaises(SystemExit):
            derive.derive_font(fonts / "ms-madi-regular.woff2", {"wght": 400})
        with self.assertRaises(SystemExit):
            derive.derive_font(fonts / "bricolage-grotesque-variable.woff2", {"wght": 600})

    def assert_qr_encodes(self, drawable: str, url: str) -> None:
        """The QR [drawable] holds [url] module for module, dark on light."""
        root = ET.parse(RES / drawable).getroot()
        qr = segno.make(url, error="m", micro=False, boost_error=False)
        size = len(qr.matrix) + 8
        self.assertEqual(str(size), root.get(A + "viewportWidth"))
        light, dark = root.findall(".//path")
        self.assertEqual("#ededea", light.get(A + "fillColor"))
        self.assertEqual("#0b0b0c", dark.get(A + "fillColor"))
        # Rebuild the module grid from the drawn runs and compare it with the encoder's matrix.
        grid = [[False] * size for _ in range(size)]
        for run in dark.get(A + "pathData").split("Z")[:-1]:
            start, rest = run[1:].split("h", 1)
            x, y = (int(v) for v in start.split(","))
            width = int(rest.split("v", 1)[0])
            for dx in range(width):
                grid[y][x + dx] = True
        expected = [[False] * size for _ in range(size)]
        for y, row in enumerate(qr.matrix):
            for x, cell in enumerate(row):
                expected[y + 4][x + 4] = bool(cell)
        self.assertEqual(expected, grid)

    def test_qr_encodes_the_repository_url(self) -> None:
        self.assertEqual("https://github.com/LunaCreatoris/Moonie-AirCast", derive.SOURCE_URL)
        self.assert_qr_encodes("drawable/aircast_source_qr.xml", derive.SOURCE_URL)

    def test_release_qr_encodes_the_latest_release_page(self) -> None:
        # The fixed page of the latest release, never an address from the update check's answer.
        self.assertEqual("https://github.com/LunaCreatoris/Moonie-AirCast/releases/latest", derive.RELEASE_URL)
        self.assert_qr_encodes("drawable/aircast_release_qr.xml", derive.RELEASE_URL)
        header = (RES / "drawable/aircast_release_qr.xml").read_text(encoding="utf-8")
        self.assertIn("the latest release's page (" + derive.RELEASE_URL + ")", header)

    def test_unsupported_svg_fails_loudly(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            svg = Path(tmp) / "bad.svg"
            svg.write_text('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1 1"><text>x</text></svg>')
            with self.assertRaises(SystemExit):
                derive.svg_paths(svg)

    def test_circle_and_rect_become_paths(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            svg = Path(tmp) / "shapes.svg"
            svg.write_text(
                '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10"><g fill="#111111">'
                '<circle cx="5" cy="5" r="2"/><rect x="1" y="1" width="2" height="3" fill="#222222"/></g></svg>'
            )
            _, shapes = derive.svg_paths(svg)
            self.assertEqual("M3,5A2,2 0 1,0 7,5A2,2 0 1,0 3,5Z", shapes[0]["d"])
            self.assertEqual("#111111", shapes[0]["fill"])
            self.assertEqual("M1,1h2v3h-2Z", shapes[1]["d"])
            self.assertEqual("#222222", shapes[1]["fill"])

    def test_polygon_becomes_a_closed_path(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            svg = Path(tmp) / "polygon.svg"
            svg.write_text(
                '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10"><g fill="#111111">'
                '<polygon points="1,2 3.5,4"/><polygon points=" 0 0, 5,0.25\n 2.1000 6 " fill="#222222"/></g></svg>'
            )
            _, shapes = derive.svg_paths(svg)
            self.assertEqual("M1,2L3.5,4Z", shapes[0]["d"])
            self.assertEqual("#111111", shapes[0]["fill"])
            self.assertEqual("M0,0L5,0.25L2.1,6Z", shapes[1]["d"])
            self.assertEqual("#222222", shapes[1]["fill"])

    def test_polygon_with_an_odd_number_of_coordinates_fails_loudly(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            svg = Path(tmp) / "odd.svg"
            svg.write_text('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1 1"><polygon points="1,2 3"/></svg>')
            with self.assertRaises(SystemExit):
                derive.svg_paths(svg)

    def test_numbers_are_formatted_the_same_everywhere(self) -> None:
        self.assertEqual("1", derive.num(1.0))
        self.assertEqual("0.5", derive.num(0.5))
        self.assertEqual("0.333", derive.num(1 / 3))
        self.assertEqual("0", derive.num(-0.0001))
        self.assertEqual("-2.25", derive.num(-2.25))


class FontSourcesTest(unittest.TestCase):
    """assets/fonts/fonts.json lists every font source with its hash, licence file and origin."""

    FONTS = ROOT / "assets" / "fonts"

    def setUp(self) -> None:
        self.entries = json.loads((self.FONTS / "fonts.json").read_text(encoding="utf-8"))

    def test_every_source_is_listed_once_and_every_listed_file_exists(self) -> None:
        files = [e["file"] for e in self.entries]
        self.assertEqual(len(files), len(set(files)))
        self.assertEqual(sorted(f.name for f in self.FONTS.glob("*.woff2")), sorted(files))
        self.assertEqual(sorted({source for source, _, _ in derive.FONTS}), sorted(files))

    def test_entries_carry_every_field(self) -> None:
        fields = {"file", "family", "version", "license", "licenseFile", "source", "sha256"}
        for entry in self.entries:
            self.assertEqual(fields, set(entry), entry.get("file"))
            self.assertEqual("OFL-1.1", entry["license"], entry["file"])
            self.assertTrue(entry["source"].startswith("https://"), entry["file"])

    def test_hashes_match_the_committed_bytes(self) -> None:
        for entry in self.entries:
            digest = hashlib.sha256((self.FONTS / entry["file"]).read_bytes()).hexdigest()
            self.assertEqual(entry["sha256"], digest, entry["file"])

    def test_every_licence_file_exists_and_no_licence_is_left_without_its_font(self) -> None:
        listed = sorted({e["licenseFile"] for e in self.entries})
        for name in listed:
            text = (self.FONTS / name).read_text(encoding="utf-8")
            self.assertIn("SIL OPEN FONT LICENSE", text.upper(), name)
        self.assertEqual(sorted(f.name for f in self.FONTS.glob("OFL-*.txt")), listed)

    def test_the_family_named_in_each_font_is_the_listed_one(self) -> None:
        for entry in self.entries:
            family = TTFont(str(self.FONTS / entry["file"]))["name"].getDebugName(1)
            self.assertTrue(family.startswith(entry["family"]), f"{entry['file']}: {family}")


if __name__ == "__main__":
    unittest.main()


def png(width: int = 4, height: int = 2, depth: int = 8, colour: int = 0, extra: list[tuple[bytes, bytes]] | None = None,
        rows: bytes | None = None) -> bytes:
    """A small PNG built by hand: [extra] chunks go between IHDR and IDAT."""
    header = struct.pack(">IIBBBBB", width, height, depth, colour, 0, 0, 0)
    pixels = rows if rows is not None else b"".join(b"\x00" + bytes(range(width)) for _ in range(height))
    body = derive._chunk(b"IHDR", header)
    for kind, data in extra or []:
        body += derive._chunk(kind, data)
    return derive.PNG_SIGNATURE + body + derive._chunk(b"IDAT", zlib.compress(pixels)) + derive._chunk(b"IEND", b"")


def chunk_types(data: bytes) -> list[bytes]:
    types, pos = [], len(derive.PNG_SIGNATURE)
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        types.append(data[pos + 4:pos + 8])
        pos += 12 + length
    return types


class HomePhotoTest(unittest.TestCase):
    """Home's Moon photograph: derived from its committed source, its pixels untouched, nothing else kept."""

    source = ROOT.joinpath(*derive.PHOTO_SOURCE.split("/"))
    output = RES / "drawable-nodpi" / "aircast_home_moon.png"

    def test_the_drawable_is_the_full_hd_greyscale_photo_with_only_its_pixels(self) -> None:
        data = self.output.read_bytes()
        self.assertEqual([b"IHDR"] + [b"IDAT"] * (len(chunk_types(data)) - 2) + [b"IEND"], chunk_types(data))
        width, height, depth, colour = struct.unpack(">IIBB", data[16:26])
        self.assertEqual((1920, 1080, 8, 0), (width, height, depth, colour))

    def test_the_pixels_are_the_source_s_byte_for_byte(self) -> None:
        def pixels(data: bytes) -> bytes:
            out, pos = b"", len(derive.PNG_SIGNATURE)
            while pos < len(data):
                (length,) = struct.unpack(">I", data[pos:pos + 4])
                if data[pos + 4:pos + 8] == b"IDAT":
                    out += data[pos + 8:pos + 8 + length]
                pos += 12 + length
            return out

        self.assertEqual(pixels(self.source.read_bytes()), pixels(self.output.read_bytes()))

    def test_the_committed_source_carries_no_metadata(self) -> None:
        # The source is kept free of editor metadata (text, time stamps, content credentials) as well as the
        # drawable: only the chunks that describe the pixels are committed.
        types = chunk_types(self.source.read_bytes())
        self.assertEqual([b"IHDR"] + [b"IDAT"] * (len(types) - 2) + [b"IEND"], types)
        for kind in (b"caBX", b"tEXt", b"iTXt", b"zTXt", b"eXIf"):
            self.assertNotIn(kind, types)

    def test_the_source_decodes_to_the_drawable_s_pixels(self) -> None:
        def decoded(data: bytes) -> bytes:
            out, pos = b"", len(derive.PNG_SIGNATURE)
            while pos < len(data):
                (length,) = struct.unpack(">I", data[pos:pos + 4])
                if data[pos + 4:pos + 8] == b"IDAT":
                    out += data[pos + 8:pos + 8 + length]
                pos += 12 + length
            return zlib.decompress(out)

        self.assertEqual(decoded(self.source.read_bytes()), decoded(self.output.read_bytes()))

    def test_ancillary_chunks_are_dropped(self) -> None:
        source = png(4, 2, extra=[(b"tEXt", b"Author\x00someone"), (b"caBX", b"credentials"), (b"tIME", bytes(7))])
        out = derive.derive_photo(source, "test.png", (4, 2))
        self.assertEqual([b"IHDR", b"IDAT", b"IEND"], chunk_types(out))
        self.assertNotIn(b"someone", out)
        self.assertEqual(out, derive.derive_photo(out, "test.png", (4, 2)))

    def test_a_photo_of_another_size_or_kind_is_refused(self) -> None:
        cases = {
            "size": png(4, 3),
            "depth": png(4, 2, depth=16),
            "colour": png(4, 2, colour=2),
            "critical chunk": png(4, 2, extra=[(b"PLTE", b"\x00\x00\x00")]),
            "short pixels": png(4, 2, rows=b"\x00\x01"),
            "bad filter": png(4, 2, rows=b"\x09" + bytes(4) + b"\x00" + bytes(4)),
            "not a png": b"GIF89a",
        }
        for name, data in cases.items():
            with self.subTest(name), self.assertRaises(SystemExit):
                derive.derive_photo(data, "test.png", (4, 2))

    def test_a_corrupt_chunk_or_a_truncated_file_is_refused(self) -> None:
        good = png(4, 2)
        corrupt = bytearray(good)
        corrupt[-20] ^= 0xFF
        for name, data in {"crc": bytes(corrupt), "truncated": good[:-6], "trailing": good + b"x"}.items():
            with self.subTest(name), self.assertRaises(SystemExit):
                derive.derive_photo(data, "test.png", (4, 2))

    def test_bytes_hidden_after_the_pixel_stream_are_refused(self) -> None:
        # Audit (low): zlib.decompress ignores what follows the end of the zlib stream, and the IDAT chunks are
        # copied as they are, so bytes appended after the stream inside IDAT (an editor's metadata, a local path)
        # would ship in the drawable although every other chunk is dropped. Such a file must be refused.
        rows = b"".join(b"\x00" + bytes(range(4)) for _ in range(2))
        header = struct.pack(">IIBBBBB", 4, 2, 8, 0, 0, 0, 0)
        hidden = zlib.compress(rows) + b"/private/path/written-by-an-editor"
        data = (derive.PNG_SIGNATURE + derive._chunk(b"IHDR", header) + derive._chunk(b"IDAT", hidden)
                + derive._chunk(b"IEND", b""))
        with self.assertRaises(SystemExit):
            derive.derive_photo(data, "test.png", (4, 2))

    def test_a_pixel_stream_that_inflates_past_the_image_is_refused_without_inflating_it_whole(self) -> None:
        # Audit (low): the pixels are inflated in one call with no bound, so a small source that inflates to
        # gigabytes exhausts the memory before the size check runs. Inflating must stop past the expected size.
        header = struct.pack(">IIBBBBB", 4, 2, 8, 0, 0, 0, 0)
        bomb = zlib.compress(bytes(64 * 1024 * 1024), 9)
        data = (derive.PNG_SIGNATURE + derive._chunk(b"IHDR", header) + derive._chunk(b"IDAT", bomb)
                + derive._chunk(b"IEND", b""))
        real_decompress, real_decompressobj = zlib.decompress, zlib.decompressobj
        sizes: list[int] = []

        def watched(*args, **kwargs):
            out = real_decompress(*args, **kwargs)
            sizes.append(len(out))
            return out

        class WatchedInflater:
            # Records every output the derivation's inflater produces, whatever call it inflates with.
            def __init__(self, *args, **kwargs):
                self._inner = real_decompressobj(*args, **kwargs)

            def decompress(self, *args, **kwargs):
                out = self._inner.decompress(*args, **kwargs)
                sizes.append(len(out))
                return out

            def flush(self, *args, **kwargs):
                out = self._inner.flush(*args, **kwargs)
                sizes.append(len(out))
                return out

            def __getattr__(self, name):
                return getattr(self._inner, name)

        derive.zlib.decompress = watched
        derive.zlib.decompressobj = WatchedInflater
        try:
            with self.assertRaises(SystemExit):
                derive.derive_photo(data, "test.png", (4, 2))
        finally:
            derive.zlib.decompress = real_decompress
            derive.zlib.decompressobj = real_decompressobj
        self.assertTrue(sizes, "the derivation inflated nothing the test could watch")
        self.assertTrue(all(size <= 2 * (4 + 1) + 1 for size in sizes), f"inflated {sizes} bytes for a 4x2 image")

    def test_the_source_s_credits_name_nasa_and_both_urls(self) -> None:
        credits = (ROOT / "assets" / "IMAGE-CREDITS.md").read_text(encoding="utf-8")
        self.assertIn('"Lunar Surface in Color"', credits)
        self.assertIn("Credit: NASA/Goddard/Arizona State University.", credits)
        self.assertIn("https://science.nasa.gov/resource/lunar-surface-in-color", credits)
        self.assertIn("https://www.nasa.gov/nasa-brand-center/images-and-media/", credits)
        self.assertIn("Its use does not imply endorsement by NASA.", credits)

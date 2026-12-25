"""Tests from a breaker round on ui/scripts/assets_derive.py: an SVG feature it does not understand fails loudly.

The converter promises that a mark using more of SVG "fails loudly, so a new mark that uses more of SVG is noticed
instead of being drawn wrong". These marks use attributes it silently drops, so the drawable would be drawn wrong.
Run with `python -m unittest -v test_unsupported_svg` from this folder, with the pinned packages installed.
"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import assets_derive as derive  # noqa: E402

SVG = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 34 34">{}</svg>'


class UnsupportedSvgFails(unittest.TestCase):
    def derive(self, body: str) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            svg = Path(tmp) / "mark.svg"
            svg.write_text(SVG.format(body), encoding="utf-8")
            derive.derive_mark(svg, "mark.svg")

    def test_transform_fails_loudly(self) -> None:
        # Expected: a transform (moves, scales, rotates a shape) is refused, not dropped.
        for body in ('<g transform="translate(10 0)"><rect width="4" height="4" fill="#fff"/></g>',
                     '<path transform="scale(2)" d="M0 0h4v4z" fill="#fff"/>'):
            with self.subTest(body=body), self.assertRaises(SystemExit):
                self.derive(body)

    def test_style_attribute_fails_loudly(self) -> None:
        # Expected: paint given in a style attribute (how most editors save it) is refused or honoured, not dropped.
        with self.assertRaises(SystemExit):
            self.derive('<rect width="4" height="4" style="fill:#ff0000"/>')

    def test_hiding_and_clipping_fail_loudly(self) -> None:
        # Expected: attributes that change what is painted (hidden, clipped, see-through, even-odd) are refused.
        for attr in ('display="none"', 'visibility="hidden"', 'opacity="0.5"', 'clip-path="url(#c)"',
                     'fill-rule="evenodd"'):
            with self.subTest(attr=attr), self.assertRaises(SystemExit):
                self.derive(f'<rect width="4" height="4" fill="#fff" {attr}/>')

    def test_other_unknown_attributes_and_paints_fail_loudly(self) -> None:
        # Rounded corners, gradients and named colours would be dropped or written as an invalid drawable colour.
        for body in ('<rect width="4" height="4" rx="1" fill="#fff"/>',
                     '<rect width="4" height="4" fill="url(#g)"/>',
                     '<path d="M0 0h4v4z" stroke="red"/>',
                     '<use href="#a"/>'):
            with self.subTest(body=body), self.assertRaises(SystemExit):
                self.derive(body)

    def test_the_message_names_the_attribute(self) -> None:
        with self.assertRaises(SystemExit) as caught:
            self.derive('<g transform="rotate(45)"><rect width="4" height="4" fill="#fff"/></g>')
        self.assertIn("unsupported attribute transform on <g>", str(caught.exception))

    def test_supported_attributes_still_convert(self) -> None:
        # The default fill rule, short colours and the inherited paint attributes stay accepted.
        self.derive('<g fill="#fff" stroke="#000000" stroke-width="2"><rect x="1" y="1" width="4" height="4" '
                    'fill-rule="nonzero"/><circle cx="2" cy="2" r="1" fill="none"/></g>')


if __name__ == "__main__":
    unittest.main()

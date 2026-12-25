import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from colors import from_bytes, from_text, to_bytes, to_text  # noqa: E402


class ColorsTest(unittest.TestCase):
    def test_colors_G1_a_part_becomes_the_nearest_step(self):
        self.assertEqual(to_bytes((0, 0.5, 1, 1)), (0, 128, 255, 255))
        self.assertEqual(to_bytes((0.4 / 255, 0.6 / 255, 200.4 / 255, 0.25)), (0, 1, 200, 64))
        self.assertEqual(to_bytes((0.2, 0.4, 0.6)), (51, 102, 153, 255))  # no opacity: full

    def test_colors_G1_what_is_outside_becomes_the_nearest_end(self):
        self.assertEqual(to_bytes((-0.5, 1.5, 300, -1)), (0, 255, 255, 0))
        self.assertEqual(to_bytes((float("nan"), 0, 0)), (0, 0, 0, 255))

    def test_colors_G2_every_byte_comes_back(self):
        for n in range(256):
            self.assertEqual(to_bytes(from_bytes((n, 255 - n, n, n))), (n, 255 - n, n, n))
        self.assertEqual(from_bytes((255, 0, 51)), (1, 0, 0.2, 1))

    def test_colors_G3_a_colour_is_written_as_the_web_does(self):
        self.assertEqual(to_text((255, 136, 0, 255)), "#ff8800")
        self.assertEqual(to_text((1, 2, 3)), "#010203")
        self.assertEqual(to_text((255, 136, 0, 254)), "#ff8800fe")
        self.assertEqual(to_text((0, 0, 0, 0)), "#00000000")

    def test_colors_G3_a_text_is_read_in_its_long_and_its_short_form(self):
        self.assertEqual(from_text("#ff8800"), (255, 136, 0, 255))
        self.assertEqual(from_text("#FF880080"), (255, 136, 0, 128))
        self.assertEqual(from_text("#f80"), (255, 136, 0, 255))
        self.assertEqual(from_text("#f807"), (255, 136, 0, 119))

    def test_colors_G4_a_text_that_is_no_colour_is_an_error(self):
        for text in ("", "#", "ff8800", "#ff", "#ff880", "#ff88001", "#ff8800001", "#gg8800", "#+18800", "#ff 800", "orange"):
            with self.assertRaises(ValueError, msg=text):
                from_text(text)

    def test_colors_G4_a_part_that_is_no_byte_is_an_error(self):
        for color in ((256, 0, 0), (0, -1, 0), (0, 0, 0.5), (0, 0, 0, 256), (0, 0), (0, 0, 0, 0, 0)):
            with self.assertRaises(ValueError, msg=str(color)):
                to_text(color)


if __name__ == "__main__":
    unittest.main()

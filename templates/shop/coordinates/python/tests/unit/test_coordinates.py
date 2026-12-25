import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from coordinates import flip_y, from_share, to_share  # noqa: E402


class CoordinatesTest(unittest.TestCase):
    def test_coordinates_G1_the_lower_border_becomes_the_upper_one(self):
        self.assertEqual(flip_y((3, 0), 100), (3, 100))
        self.assertEqual(flip_y((3, 100), 100), (3, 0))
        self.assertEqual(flip_y((-7, 30), 100), (-7, 70))
        self.assertEqual(flip_y((0, 130), 100), (0, -30))  # outside stays outside

    def test_coordinates_G2_flipped_twice_it_is_where_it_was(self):
        for place in ((0, 0), (5, 12.5), (-1, 90)):
            self.assertEqual(flip_y(flip_y(place, 64), 64), place)

    def test_coordinates_G3_the_corners_are_0_and_1_in_a_picture_of_any_size(self):
        for size in ((800, 600), (3, 0.5)):
            self.assertEqual(to_share((0, 0), size), (0, 0))
            self.assertEqual(to_share(size, size), (1, 1))
        self.assertEqual(to_share((200, 450), (800, 600)), (0.25, 0.75))

    def test_coordinates_G4_the_place_comes_back(self):
        self.assertEqual(from_share(to_share((300, 90), (400, 120)), (400, 120)), (300, 90))

    def test_coordinates_G4_the_same_part_of_another_picture(self):
        self.assertEqual(from_share(to_share((600, 150), (800, 600)), (160, 120)), (120, 30))

    def test_coordinates_G5_a_picture_without_a_size_is_an_error(self):
        for size in ((0, 10), (10, 0), (-1, 10), (10, -1), (float("nan"), 10)):
            with self.assertRaises(ValueError):
                to_share((1, 1), size)
            with self.assertRaises(ValueError):
                from_share((1, 1), size)


if __name__ == "__main__":
    unittest.main()

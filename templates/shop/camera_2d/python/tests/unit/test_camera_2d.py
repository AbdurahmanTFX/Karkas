import math
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from camera_2d import Camera2D  # noqa: E402


def far(a, b):
    return math.hypot(a[0] - b[0], a[1] - b[1])


def near(a, b, by=1e-9):
    return far(a, b) <= by


class Camera2DTest(unittest.TestCase):
    def test_camera_2d_G1_rigid_keeps_the_player_in_the_middle(self):
        c = Camera2D()
        for player in ((3, 4), (500, -20), (500.5, 900)):
            self.assertEqual(c.update(player, 0.016), player)
        c = Camera2D(mode="smooth")
        c.set_mode("rigid")
        self.assertEqual(c.update((7, 8), 0.016), (7, 8))
        with self.assertRaises(ValueError):
            c.set_mode("wild")
        with self.assertRaises(ValueError):
            Camera2D(mode="wild")

    def test_camera_2d_G1_the_first_picture_is_on_the_player_in_any_mode(self):
        for mode in ("rigid", "lag", "smooth"):
            c = Camera2D(mode=mode, speed=100, half_life=0.1)
            self.assertEqual(c.update((300, 70), 0.1), (300, 70))
            self.assertTrue(near(c.update((320, 70), 0.1), (320 if mode == "rigid" else 310, 70)))  # and goes on from there

    def test_camera_2d_G2_lag_is_never_further_behind_than_the_limit(self):
        c = Camera2D(mode="lag", lag=50, speed=100)
        c.update((0, 0), 0.1)
        most = 0
        for i in range(1, 60):
            player = (30 * i, 40 * i)  # 500 a second, five times as fast as the camera
            behind = far(c.update(player, 0.1), player)
            most = max(most, behind)
            self.assertLessEqual(behind, 50 + 1e-9)
        self.assertAlmostEqual(most, 50)
        # Behind, on the way of the player.
        x, y = c.update((60 * 30, 60 * 40), 0.1)
        self.assertAlmostEqual(x, 60 * 30 - 30)
        self.assertAlmostEqual(y, 60 * 40 - 40)

    def test_camera_2d_G2_lag_catches_up_when_the_player_stands(self):
        c = Camera2D(mode="lag", lag=50, speed=100)
        c.update((0, 0), 0.1)
        self.assertTrue(near(c.update((40, 0), 0.1), (10, 0)))
        self.assertTrue(near(c.update((40, 0), 0.1), (20, 0)))
        self.assertTrue(near(c.update((40, 0), 0), (20, 0)))
        self.assertTrue(near(c.update((40, 0), -1), (20, 0)))  # a clock that goes back is no time
        self.assertTrue(near(c.update((40, 0), 0.15), (35, 0)))
        self.assertEqual(c.update((40, 0), 0.1), (40, 0))
        self.assertEqual(c.update((40, 0), 0.1), (40, 0))

    def test_camera_2d_G3_smooth_comes_nearer_and_never_passes_the_player(self):
        c = Camera2D(mode="smooth", half_life=0.2)
        c.update((0, 0), 0.1)
        before = 0
        for i in range(40):
            x, y = c.update((100, 50), 0.05 if i % 2 else 0.3)
            self.assertGreater(x, before)
            self.assertLess(x, 100)
            self.assertAlmostEqual(y, x / 2)
            before = x
        self.assertGreater(before, 99.9)
        self.assertLessEqual(c.update((100, 50), 1e6)[0], 100)

    def test_camera_2d_G3_smooth_goes_the_same_way_at_any_frame_rate(self):
        slow, fast = (Camera2D(mode="smooth", half_life=0.2) for _ in range(2))
        slow.update((0, 0), 0.1)
        fast.update((0, 0), 0.1)
        there = slow.update((100, 0), 0.2)
        self.assertTrue(near(there, (50, 0)))  # half of the way in its half life
        for _ in range(20):
            step = fast.update((100, 0), 0.01)
        self.assertTrue(near(step, there))

    def test_camera_2d_G4_a_new_mode_moves_the_picture_without_a_jump(self):
        for first, second in (("smooth", "rigid"), ("smooth", "lag"), ("lag", "rigid"), ("rigid", "smooth")):
            c = Camera2D(mode=first, lag=60, speed=10, half_life=10, change=0.5)
            c.update((0, 0), 0.01)
            place = c.update((50, 0), 0.01)
            behind = 50 - place[0]
            c.set_mode(second)
            for _ in range(60):
                now = c.update((50, 0), 0.01)
                self.assertLessEqual(far(now, place), behind * 0.01 / 0.5 + 10 * 0.01 + 1e-9)
                self.assertGreaterEqual(now[0], place[0] - 1e-9)
                place = now

    def test_camera_2d_G4_after_the_change_the_new_mode_is_there(self):
        c = Camera2D(mode="smooth", half_life=10, change=0.5)
        c.update((0, 0), 0.1)
        start = c.update((100, 60), 0.1)[0]
        c.set_mode("rigid")
        x, y = c.update((100, 60), 0.25)
        self.assertAlmostEqual(x, 100 - (100 - start) / 2)
        self.assertAlmostEqual(y, x * 0.6)
        self.assertEqual(c.update((100, 60), 0.25), (100, 60))
        self.assertEqual(c.update((180, 5), 0.01), (180, 5))
        # The mode it is in already changes nothing.
        c.set_mode("rigid")
        self.assertEqual(c.update((300, 5), 0.01), (300, 5))
        # Without time for the change the new mode is there at once.
        c = Camera2D(mode="smooth", half_life=10, change=0)
        c.update((0, 0), 0.1)
        c.set_mode("rigid")
        self.assertEqual(c.update((100, 0), 0.01), (100, 0))

    def test_camera_2d_G5_the_picture_never_leaves_the_level(self):
        c = Camera2D(view=(200, 100))
        c.set_bounds((0, 0, 1000, 400))
        self.assertEqual(c.update((10, 390), 0.01), (100, 350))
        self.assertEqual(c.update((990, 20), 0.01), (900, 50))
        self.assertEqual(c.update((500, 200), 0.01), (500, 200))
        c.set_bounds(None)
        self.assertEqual(c.update((10, 390), 0.01), (10, 390))
        for bad in ((10, 0, 0, 10), (0, 10, 10, 0)):
            with self.assertRaises(ValueError):
                c.set_bounds(bad)

    def test_camera_2d_G5_a_small_level_is_in_the_middle(self):
        c = Camera2D(view=(200, 100))
        c.set_bounds((0, 0, 120, 400))
        self.assertEqual(c.update((10, 200), 0.01), (60, 200))
        c.set_bounds((7, 9, 7, 9))  # a level of one point
        self.assertEqual(c.update((500, 200), 0.01), (7, 9))
        c.set_bounds((0, 20, 1000, 80))
        self.assertEqual(c.update((500, 200), 0.01), (500, 50))


if __name__ == "__main__":
    unittest.main()

import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from fixed_step import FixedStep  # noqa: E402


class FixedStepTest(unittest.TestCase):
    def test_fixed_step_G1_the_steps_keep_up_with_the_time(self):
        s = FixedStep(0.01)
        time = steps = 0
        for frame in range(1000):
            elapsed = 0.001 * (frame * 7 % 40)  # 0 to 39 ms
            time += elapsed
            steps += s.advance(elapsed)
            self.assertLessEqual(steps * 0.01, time + 1e-9)
            self.assertGreater((steps + 1) * 0.01, time - 1e-9)
        self.assertGreater(steps, 1900)

    def test_fixed_step_G1_short_frames_add_up_to_a_step(self):
        s = FixedStep(0.25)
        self.assertEqual([s.advance(0.125) for _ in range(4)], [0, 1, 0, 1])
        self.assertEqual(s.advance(0.75), 3)

    def test_fixed_step_G1_a_clock_that_goes_back_is_no_time(self):
        s = FixedStep(0.25)
        s.advance(0.125)
        self.assertEqual([s.advance(-100), s.advance(0.125)], [0, 1])

    def test_fixed_step_G1_a_step_that_takes_no_time_is_refused(self):
        for dt in (0, -0.25, float("nan")):
            with self.assertRaises(ValueError, msg=f"{dt}"):
                FixedStep(dt)

    def test_fixed_step_G2_a_limit_below_one_step_is_refused(self):
        for most in (0, -1, float("nan")):
            with self.assertRaises(ValueError, msg=f"{most}"):
                FixedStep(0.25, most)

    def test_fixed_step_G2_a_time_without_an_end_is_a_long_halt_and_one_that_is_none_is_no_time(self):
        s = FixedStep(0.25)
        s.advance(0.125)
        self.assertEqual([s.advance(float("nan")), s.advance(0.125)], [0, 1])
        self.assertEqual([s.advance(float("inf")), s.blend(), s.advance(0.25)], [5, 0, 1])

    def test_fixed_step_G2_after_a_long_halt_no_more_than_the_limit(self):
        s = FixedStep(0.25)
        self.assertEqual([s.advance(1.25), s.advance(60), s.blend()], [5, 5, 0])
        self.assertEqual(s.advance(0.25), 1)  # the rest is dropped
        self.assertEqual(FixedStep(0.25, 2).advance(0.75), 2)

    def test_fixed_step_G3_the_blend_says_how_much_of_the_next_step_has_passed(self):
        s = FixedStep(0.25)
        self.assertEqual(s.blend(), 0)
        s.advance(0.3125)
        self.assertEqual(s.blend(), 0.25)
        s.advance(0.125)
        self.assertEqual(s.blend(), 0.75)


if __name__ == "__main__":
    unittest.main()

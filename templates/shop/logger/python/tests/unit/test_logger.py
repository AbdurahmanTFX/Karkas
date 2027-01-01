import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from logger import Logger, utc_time  # noqa: E402


class LoggerTest(unittest.TestCase):
    def setUp(self):
        self.written = []

    def logger(self, level="debug", **options):
        return Logger(self.written.append, level, now=lambda: "12:00", **options)

    def test_logger_G1_only_the_chosen_level_and_above_are_written(self):
        log = self.logger("warn")
        for level in ("debug", "info", "warn", "error"):
            log.log(level, "x")
        self.assertEqual(self.written, ["12:00 warn x", "12:00 error x"])
        usual = Logger(self.written.append)
        usual.log("debug", "y")
        self.assertEqual(len(self.written), 2)
        usual.log("info", "y")
        self.assertEqual(len(self.written), 3)

    def test_logger_G2_the_last_lines_of_every_level_are_kept(self):
        log = self.logger("error", keep=2)
        log.log("info", "a")
        log.log("debug", "b")
        self.assertEqual(log.last(), ["12:00 info a", "12:00 debug b"])
        log.log("info", "c")
        self.assertEqual(log.last(), ["12:00 debug b", "12:00 info c"])
        self.assertEqual(self.written, [])

    def test_logger_G2_a_sink_that_fails_disturbs_nobody(self):
        def full(line):
            raise OSError("disk full")

        log = Logger(full, now=lambda: "12:00")
        log.log("error", "a")
        self.assertEqual(log.last(), ["12:00 error a"])

    def test_logger_G3_the_value_of_a_secret_field_is_not_written(self):
        log = self.logger()
        log.log("info", "in", user="ann", password="pw", accessToken="abc", API_KEY="xyz")
        self.assertEqual(self.written, ["12:00 info in user=ann password=*** accessToken=*** API_KEY=***"])
        self.assertEqual(log.last(), self.written)

    def test_logger_G3_the_words_of_secrets_are_the_same_in_big_letters(self):
        written = []
        Logger(written.append, secrets=("apiKey", "ПАРОЛЬ"), now=lambda: "12:00").log("info", "in", APIKEY=1, old_apikey=2, пароль=3, key=4)
        self.assertEqual(written, ["12:00 info in APIKEY=*** old_apikey=*** пароль=*** key=4"])

    def test_logger_G4_a_line_has_its_time_level_message_and_fields(self):
        self.logger().log("warn", "disk almost full", free=12, path="/a b", note="", said='"a=b"')
        self.assertEqual(self.written, ['12:00 warn disk almost full free=12 path="/a b" note="" said="\\"a=b\\""'])
        self.assertRegex(utc_time(), r"\A\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ\Z")

    def test_logger_G4_a_message_is_one_line_whatever_it_holds(self):
        self.logger().log("info", "a\n12:00 error forged\r\x1b[31m\u2028", x="b\nc")
        self.assertEqual(self.written, ["12:00 info a\\n12:00 error forged  [31m  x=b\\nc"])
        self.logger().log("info", "form", **{"a\n12:00 error": "1", "b c=d": "2", "": "3", "id\x85": "4\u2029"})
        self.assertEqual(self.written[1], '12:00 info form "a\\n12:00 error"=1 "b c=d"=2 ""=3 "id "="4 "')


if __name__ == "__main__":
    unittest.main()

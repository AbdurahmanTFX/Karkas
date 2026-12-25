import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from router import Router  # noqa: E402


class RouterTest(unittest.TestCase):
    def setUp(self):
        self.r = Router()
        self.r.add("GET", "/notes/{id}", "read")
        self.r.add("GET", "/notes/new", "form")
        self.r.add("GET", "/notes", "list")
        self.r.add("POST", "/notes", "create")
        self.r.add("GET", "/{user}/notes/{id}", "theirs")

    def get(self, path):
        return self.r.find("GET", path)

    def test_router_G1_a_path_finds_its_route(self):
        self.assertEqual(self.get("/notes").route, "list")
        self.assertEqual(self.r.find("POST", "/notes").route, "create")
        self.assertEqual(self.get("/notes/7")[:2], ("read", {"id": "7"}))
        self.assertEqual(self.get("/ann/notes/7")[:2], ("theirs", {"user": "ann", "id": "7"}))

    def test_router_G1_a_fixed_part_goes_before_a_parameter(self):
        self.assertEqual(self.get("/notes/new")[:2], ("form", {}))
        self.r.add("GET", "/a/{x}/{y}", "early")
        self.r.add("GET", "/{x}/b/c", "late")
        self.r.add("GET", "/a/{x}/c", "best")
        self.assertEqual(self.get("/a/b/c").route, "best")
        self.assertEqual(self.get("/a/b/d").route, "early")

    def test_router_G1_a_path_nobody_added_finds_nothing(self):
        for path in ("/", "", "/note", "/notes/7/8/9", "/notes/", "notes", "/Notes", "/notes/{id}/"):
            self.assertEqual(self.get(path), (None, {}, []))

    def test_router_G2_parameters_come_decoded(self):
        self.assertEqual(self.get("/notes/a%20b").params, {"id": "a b"})
        self.assertEqual(self.get("/notes/%D0%AF%d0%b9").params, {"id": "Яй"})
        self.assertEqual(self.get("/n%6Ftes/new").route, "form")

    def test_router_G2_an_encoded_slash_stays_inside_its_part(self):
        self.assertEqual(self.get("/notes/a%2Fb").params, {"id": "a/b"})

    def test_router_G2_a_broken_encoding_stays_as_it_is(self):
        for text in ("100%", "%z1", "%1z", "a%2"):
            self.assertEqual(self.get("/notes/" + text).params, {"id": text})

    def test_router_G3_a_path_with_other_methods_says_which_ones(self):
        self.assertEqual(self.r.find("DELETE", "/notes"), (None, {}, ["GET", "POST"]))
        self.r.add("DELETE", "/notes/new", "drop")
        self.assertEqual(self.r.find("PUT", "/notes/new").allowed, ["GET", "DELETE"])


if __name__ == "__main__":
    unittest.main()

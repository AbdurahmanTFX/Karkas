import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from permissions import Permissions  # noqa: E402


class PermissionsTest(unittest.TestCase):
    def setUp(self):
        self.p = Permissions()

    def test_permissions_G1_a_role_may_do_what_was_granted_to_it(self):
        self.p.grant("editor", "notes.edit")
        self.assertTrue(self.p.can("editor", "notes.edit"))
        self.assertFalse(self.p.can("editor", "notes.delete"))
        self.assertFalse(self.p.can("reader", "notes.edit"))

    def test_permissions_G1_a_role_may_do_what_the_roles_it_includes_may_do(self):
        self.p.grant("reader", "notes.read")
        self.p.grant("editor", "notes.edit")
        self.p.grant("editor", "notes.move")
        self.assertTrue(self.p.include("editor", "reader"))
        self.assertTrue(self.p.include("ann", "editor"))
        self.assertTrue(self.p.can("ann", "notes.read"))
        self.assertTrue(self.p.can("ann", "notes.edit"))
        self.assertFalse(self.p.can("reader", "notes.edit"))
        self.assertFalse(self.p.can("ann", "users.edit"))

    def test_permissions_G1_a_star_stands_for_everything_under_a_name(self):
        self.p.grant("editor", "notes.*")
        self.p.grant("admin", "*")
        self.assertTrue(self.p.can("editor", "notes.edit"))
        self.assertTrue(self.p.can("editor", "notes.tags.add"))
        self.assertFalse(self.p.can("editor", "users.edit"))
        self.assertTrue(self.p.can("admin", "users.edit"))

    def test_permissions_G1_what_was_taken_back_is_not_allowed_any_more(self):
        self.p.grant("editor", "notes.edit")
        self.assertTrue(self.p.revoke("editor", "notes.edit"))
        self.assertFalse(self.p.revoke("editor", "notes.edit"))
        self.assertFalse(self.p.revoke("nobody", "notes.edit"))
        self.assertFalse(self.p.can("editor", "notes.edit"))

    def test_permissions_G1_a_role_that_was_taken_out_counts_no_more(self):
        self.p.grant("reader", "notes.read")
        self.p.grant("editor", "notes.edit")
        self.p.include("editor", "reader")
        self.p.include("ann", "editor")
        self.assertFalse(self.p.exclude("ann", "reader"))  # ann has it only through editor
        self.assertTrue(self.p.can("ann", "notes.read"))
        self.assertTrue(self.p.exclude("ann", "editor"))
        self.assertFalse(self.p.exclude("ann", "editor"))
        self.assertFalse(self.p.exclude("nobody", "editor"))
        self.assertFalse(self.p.can("ann", "notes.edit"))
        self.assertFalse(self.p.can("ann", "notes.read"))
        self.assertTrue(self.p.can("editor", "notes.read"))
        self.assertTrue(self.p.include("editor", "ann"))  # no circle any more

    def test_permissions_G2_what_nobody_named_is_refused(self):
        self.assertFalse(self.p.can("editor", "notes.edit"))
        self.p.grant("editor", "notes.edit")
        self.assertFalse(self.p.can("", "notes.edit"))
        self.assertFalse(self.p.can("editor", ""))

    def test_permissions_G2_a_name_that_only_begins_alike_is_refused(self):
        self.p.grant("editor", "notes.*")
        self.assertFalse(self.p.can("editor", "notesbook.edit"))
        self.assertFalse(self.p.can("editor", "notes"))
        self.assertFalse(self.p.can("editors", "notes.edit"))

    def test_permissions_G3_two_roles_do_not_include_each_other(self):
        self.assertTrue(self.p.include("a", "b"))
        self.assertTrue(self.p.include("b", "c"))
        self.assertFalse(self.p.include("b", "a"))
        self.assertFalse(self.p.include("c", "a"))
        self.assertFalse(self.p.include("a", "a"))
        self.p.grant("a", "x")
        self.assertFalse(self.p.can("c", "x"))
        self.assertTrue(self.p.include("a", "c"))  # two ways to one role are no circle


if __name__ == "__main__":
    unittest.main()

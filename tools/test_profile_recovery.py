"""Run with python -B tools/test_profile_recovery.py. No real profiles are used."""

import base64
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import json
import os
from pathlib import Path
import tempfile
import unittest

if __package__:
    from . import profile_recovery
else:
    import profile_recovery


NODE = "connections/one.qxray.json"
EXTRA = "connections/two.qxray.json"
PRIVATE = b'{"password":"private-marker"}\n'
OLD = "undo-1700000000000-11111111-1111-4111-8111-111111111111.json"
NEW = "undo-1700000000001-22222222-2222-4222-8222-222222222222.json"


def journal(changes):
    return json.dumps({key: None if value is None else base64.b64encode(value).decode("ascii")
                       for key, value in changes.items()}).encode()


class RecoveryTests(unittest.TestCase):
    def setUp(self):
        tmp = Path(__file__).resolve().parents[1] / ".tmp"
        tmp.mkdir(exist_ok=True)
        sandbox = tempfile.TemporaryDirectory(dir=tmp)
        self.addCleanup(sandbox.cleanup)
        self.root = Path(sandbox.name)
        self.source = self.root / "source"
        self.output = self.root / "export"
        self.backups = self.source / "backups"
        self.backups.mkdir(parents=True)
        (self.source / "connections").mkdir()
        self.seed = {
            "connections.json": b'{"one":{"displayName":"private-marker"}}',
            "groups.json": b'{"g":{"connections":["one"]}}',
            "routes.json": b'{"main":{}}',
            NODE: PRIVATE,
        }
        for name, data in self.seed.items():
            (self.source / name).write_bytes(data)

    def run_command(self, *args, expected=0):
        output = StringIO()
        with redirect_stdout(output), redirect_stderr(output):
            status = profile_recovery.main([str(arg) for arg in args])
        self.assertNotIn("private-marker", output.getvalue())
        self.assertNotIn(str(self.root), output.getvalue())
        self.assertEqual(status, expected, output.getvalue())
        return output.getvalue()

    @staticmethod
    def tree(folder):
        return {item.relative_to(folder).as_posix(): item.read_bytes() for item in folder.rglob("*") if item.is_file()}

    def test_pending_and_two_incremental_records_recover_damaged_index(self):
        # The older commit added two, the newer deleted one. Interrupted edits
        # then changed two and routes. Recovering the oldest needs all three.
        middle = b'{"one":{},"two":{}}'
        (self.backups / OLD).write_bytes(journal({"connections.json": self.seed["connections.json"], EXTRA: None}))
        (self.backups / NEW).write_bytes(journal({"connections.json": middle, NODE: PRIVATE,
                                                  "groups.json": self.seed["groups.json"]}))
        (self.backups / "pending.json").write_bytes(journal({EXTRA: b'{"saved":true}', "routes.json": self.seed["routes.json"]}))
        (self.source / NODE).unlink()
        (self.source / EXTRA).write_bytes(b'{"partial":true}')
        (self.source / "routes.json").write_bytes(b"bad")
        (self.source / "connections.json").write_bytes(b'{"broken":')
        (self.source / "groups.json").write_bytes(b'{"g":{"connections":["two"]}}')
        (self.source / "qxray.conf").write_bytes(PRIVATE)
        before = self.tree(self.source)
        listing = self.run_command("list", self.source)
        self.assertEqual(listing.splitlines(), ["current unavailable", NEW + " available 2", OLD + " available 1"])
        self.run_command("restore", self.source, OLD, self.output)
        self.assertEqual(self.tree(self.output), self.seed)
        self.run_command("restore", self.source, NEW, self.root / "middle")
        self.assertEqual(self.tree(self.root / "middle"), {**self.seed, "connections.json": middle, EXTRA: b'{"saved":true}'})
        self.assertEqual(self.tree(self.source), before)

    def test_current_rolls_back_pending_and_keeps_unindexed_nodes(self):
        (self.source / EXTRA).write_bytes(b"{}")
        (self.backups / "pending.json").write_bytes(journal({NODE: PRIVATE, "routes.json": None}))
        (self.source / NODE).write_bytes(b"bad")
        self.run_command("restore", self.source, "current", self.output)
        expected = {**self.seed, EXTRA: b"{}"}
        del expected["routes.json"]
        self.assertEqual(self.tree(self.output), expected)
        self.assertTrue((self.backups / "pending.json").exists())
        if os.name == "posix":
            self.assertEqual((self.output / NODE).stat().st_mode & 0o077, 0)

    def test_only_new_independent_destinations_are_accepted(self):
        self.output.mkdir()
        before = self.tree(self.source)
        for output in [self.source, self.output, self.source / "copy", self.source / "connections" / "sub",
                       self.root / "absent" / "sub", self.root / "source" / ".." / "escape"]:
            with self.subTest(output=output):
                self.run_command("restore", self.source, "current", output, expected=1)
        self.assertFalse((self.source / "copy").exists())
        self.assertFalse((self.root / "escape").exists())
        self.assertEqual(list(self.output.iterdir()), [])
        self.assertEqual(self.tree(self.source), before)

    def test_invalid_journal_keys_do_not_become_paths(self):
        for key in ("../escape", "connections/../escape.qxray.json", "connections/one\\two.qxray.json",
                    "connections/one:stream.qxray.json", "connections/NUL.qxray.json", "qxray.conf", str(self.root / "absolute")):
            with self.subTest(key=key):
                (self.backups / NEW).write_bytes(journal({key: PRIVATE}))
                self.run_command("restore", self.source, NEW, self.output, expected=1)
                self.assertFalse(self.output.exists())
        self.assertFalse((self.root / "absolute").exists())

    def test_bad_intermediate_record_cannot_be_skipped(self):
        (self.backups / OLD).write_bytes(journal({NODE: b"{}"}))
        for data in (b"{}", b"[]", b"{", b'{"routes.json":false}', b'{"routes.json":"%%%"}',
                     b'{"routes.json":null,"routes.json":null}'):
            with self.subTest(data=data):
                (self.backups / NEW).write_bytes(data)
                self.run_command("restore", self.source, OLD, self.output, expected=1)
                self.assertFalse(self.output.exists())
        self.run_command("restore", self.source, "../" + OLD, self.output, expected=1)

    def test_all_five_deltas_are_applied_in_commit_order(self):
        names = [OLD.replace("1700000000000", str(1700000000000 + i)) for i in range(5)]
        for i in (3, 0, 4, 1, 2):
            (self.backups / names[i]).write_bytes(journal({NODE: json.dumps({"version": i}).encode()}))
        listing = self.run_command("list", self.source)
        self.assertEqual([line.split()[0] for line in listing.splitlines()], ["current", *reversed(names)])
        self.run_command("restore", self.source, names[0], self.output)
        self.assertEqual(json.loads((self.output / NODE).read_bytes()), {"version": 0})

    def test_bad_pending_is_not_ignored_even_when_current_files_look_valid(self):
        (self.backups / "pending.json").write_bytes(b'{"groups.json":"private-marker"}')
        self.run_command("restore", self.source, "current", self.output, expected=1)
        self.assertFalse(self.output.exists())

    def test_unrecognized_or_incomplete_profiles_are_not_published(self):
        for data in (b'{"g":{"connections":["missing"]}}', b'{"g":{"connections":"one"}}', b'{"g":false}'):
            (self.source / "groups.json").write_bytes(data)
            self.run_command("restore", self.source, "current", self.output, expected=1)
        (self.source / "groups.json").write_bytes(self.seed["groups.json"])
        (self.source / NODE).unlink()
        self.run_command("restore", self.source, "current", self.output, expected=1)
        self.assertFalse(self.output.exists())

    def test_indistinguishable_commit_times_are_not_ordered_by_uuid(self):
        other = OLD.replace("11111111-", "22222222-")
        for name in (OLD, other):
            (self.backups / name).write_bytes(journal({NODE: PRIVATE}))
            os.utime(self.backups / name, (1700000000, 1700000000))
        self.run_command("restore", self.source, OLD, self.output, expected=1)
        self.assertFalse(self.output.exists())

    def test_rejects_hard_links(self):
        os.link(self.source / NODE, self.root / "outside")
        self.run_command("restore", self.source, "current", self.output, expected=1)
        self.assertFalse(self.output.exists())

    def test_rejects_linked_sources_parents_and_journals(self):
        def directory_link(alias, target):
            if os.name == "nt":
                # Directory junctions exercise the reparse-point guard even
                # where ordinary accounts lack permission to create symlinks.
                import _winapi
                _winapi.CreateJunction(str(target), str(alias))
            else:
                alias.symlink_to(target, target_is_directory=True)

        alias = self.root / "alias"
        directory_link(alias, self.source)
        self.run_command("list", alias, expected=1)
        self.run_command("restore", self.source, "current", alias / "copy", expected=1)
        other = self.root / "other"
        other.mkdir()
        (other / "pending.json").write_bytes(journal({NODE: b"{}"}))
        self.backups.rmdir()
        directory_link(self.backups, other)
        self.run_command("restore", self.source, "current", self.output, expected=1)
        self.assertFalse(self.output.exists())
        self.assertFalse((self.source / "copy").exists())


if __name__ == "__main__":
    unittest.main()

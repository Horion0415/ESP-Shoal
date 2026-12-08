"""Check Studio export ownership and atomic publication."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "simulator"))
from sd_export import export_pack


class ExportTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name).resolve()
        self.source = self.root / "pack"
        self.source.mkdir()
        (self.source / "pack.bin").write_bytes(b"pack")
        for name in ("aquarium.sav", "aquarium.tmp", "Aquarium.BAK"):
            (self.source / name).write_bytes(b"tank")
        self.dest = self.root / "card" / "shoal"

    def test_repeat_exports_create_independent_packs(self):
        with patch("subprocess.run") as check:
            first, size = export_pack(self.source, "", "checker", self.root / "exports")
            second, _ = export_pack(self.source, "", "checker", self.root / "exports")
        self.assertNotEqual(first, second)
        self.assertEqual(size, 4)
        self.assertEqual(check.call_count, 2)
        for out in (first, second):
            self.assertEqual([p.name for p in out.iterdir()], ["pack.bin"])
            self.assertEqual((out / "pack.bin").read_bytes(), b"pack")
        self.assertTrue((self.source / "aquarium.sav").is_file())

    def test_existing_and_overlapping_directories_are_preserved(self):
        self.dest.mkdir(parents=True)
        (self.dest / "notes.txt").write_text("keep")
        for dest in (self.dest, self.source, self.root, self.source / "output"):
            with self.subTest(dest=dest), self.assertRaises(ValueError):
                export_pack(self.source, str(dest), "unused", self.root / "exports")
        self.assertEqual((self.dest / "notes.txt").read_text(), "keep")

    def test_bad_pack_never_replaces_empty_destination(self):
        self.dest.mkdir(parents=True)
        error = subprocess.CalledProcessError(1, ["checker"])
        with patch("subprocess.run", side_effect=error), self.assertRaises(type(error)):
            export_pack(self.source, str(self.dest), "checker", self.root / "exports")
        self.assertEqual(list(self.dest.iterdir()), [])
        self.assertEqual(list(self.dest.parent.iterdir()), [self.dest])


if __name__ == "__main__":
    unittest.main()

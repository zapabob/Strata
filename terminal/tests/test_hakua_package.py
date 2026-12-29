"""The pinned Hakua wheel must be selected locally even with an index enabled."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import types
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
PACKAGING = ROOT / "tools" / "packaging"
sys.path.insert(0, str(PACKAGING))
import package_terminal as pt


class HakuaPackage(unittest.TestCase):
    def test_locked_install_uses_the_exact_vendor_wheel_and_retains_hash_check(self):
        lock = pt.lock_for("windows-x86_64")
        expected = pt.lock_names(lock)
        invocations = []
        filename = "hakua_memory-0.5.1-py3-none-any.whl"
        receipt = PACKAGING / "vendor/hakua-memory/RECEIPT.md"
        pin = "05fb5c4da6bb1223cbb05e41bda9173c13a426a72b95690ce114547b7e91f0d8"
        self.assertIn(f"| {filename} | 166746 | {pin} |", receipt.read_text(encoding="utf-8"))
        self.assertIn("--hash=sha256:" + pin, lock.read_text(encoding="utf-8"))
        actual = receipt.parent / filename
        if actual.is_file():
            self.assertEqual(hashlib.sha256(actual.read_bytes()).hexdigest(), pin)

        def run(command, **kwargs):
            invocations.append(command)
            if "install" in command:
                resolved = Path(command[command.index("-r") + 1]).read_text(encoding="utf-8")
                if vendor.is_file():
                    self.assertIn("hakua-memory @ " + vendor.resolve().as_uri(), resolved)
                    self.assertNotIn("hakua-memory==0.5.1", resolved)
                else:
                    self.assertIn("hakua-memory==0.5.1", resolved)
                    self.assertNotIn("hakua-memory @ ", resolved)
                self.assertIn("--hash=sha256:" + pin, resolved)
                self.assertIn("--require-hashes", command)
                self.assertIn("--no-deps", command)
            output = json.dumps([{"name": name, "version": version} for name, version in expected.items()])
            return types.SimpleNamespace(stdout=output)

        with tempfile.TemporaryDirectory() as directory, patch.object(pt.subprocess, "run", side_effect=run):
            # A clean checkout contains the receipt only. Exercise both branches
            # without a network request or a binary dependency in the test tree.
            scratch = Path(directory)
            vendor = scratch / "vendor/hakua-memory" / filename
            vendor.parent.mkdir(parents=True)
            with patch.object(pt, "PKG", scratch):
                for bundled in (False, True):
                    if bundled:
                        vendor.touch()
                    installed = pt.install_locked(Path("bundled-python"), lock, scratch)
                    self.assertEqual(installed["hakua-memory"], "0.5.1")
        self.assertEqual(len(invocations), 6)  # install, dependency check, exact inventory for both layouts

    def test_windows_launcher_hashes_do_not_depend_on_the_staging_path(self):
        results = []
        for stamp in ("build_a", "build_b"):
            with tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                scripts = root / "python/Scripts"
                scripts.mkdir(parents=True)
                (scripts / "tool.exe").write_bytes(stamp.encode())
                meta = root / "python/Lib/site-packages/tool-1.dist-info"
                meta.mkdir(parents=True)
                record = meta / "RECORD"
                keep = ('"tool/a,b.py",sha256=source,10\n'
                        'tool/bin/tool.exe,sha256=keep,6\n'
                        '../../Scripts/not-removed.exe,sha256=other,3\n'
                        'tool-1.dist-info/RECORD,,\n')
                record.write_text(f"../../Scripts/tool.exe,sha256={stamp},7\n" + keep, encoding="utf-8")
                removed = pt.drop_build_path_launchers(root, root, "windows-x86_64")
                self.assertEqual(removed, ["tool.exe"])
                self.assertFalse(scripts.exists())
                self.assertEqual(record.read_text(encoding="utf-8"), keep)
                results.append(record.read_bytes())
        self.assertEqual(results[0], results[1])

    def test_public_bundle_drops_local_origin_path_and_record_entry(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            meta = root / "python/Lib/site-packages/hakua_memory-0.5.1.dist-info"
            meta.mkdir(parents=True)
            (meta / "direct_url.json").write_text('{"url":"file:///private-build/wheel.whl"}')
            (meta / "RECORD").write_text("hakua_memory-0.5.1.dist-info/direct_url.json,sha256=old,12\nkeep.py,sha256=keep,5\n")
            removed = pt.drop_build_path_launchers(root, root, "windows-x86_64")
            self.assertFalse((meta / "direct_url.json").exists())
            self.assertEqual((meta / "RECORD").read_text().strip(), "keep.py,sha256=keep,5")
            self.assertTrue(any(name.endswith("direct_url.json") for name in removed))

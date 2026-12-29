"""Changing the product version must retire every previous asset approval."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from bump_hakua_product_version import manual_fields, sync_manual_manifest
from release.manual_windows_gate import additional_names, contract


class ProductVersionTest(unittest.TestCase):
    def test_new_archive_names_invalidate_both_receipts(self):
        old = dict(manual_fields("0.17.0"), distribution="unsigned-manual", windows_qualified=True,
                   additional_assets=list(additional_names("v0.17.0")), additional_assets_qualified=True)
        new = sync_manual_manifest(old, "0.18.0")
        self.assertEqual(new["additional_assets"], list(additional_names("v0.18.0")))
        self.assertIs(new["windows_qualified"], False)
        self.assertIs(new["additional_assets_qualified"], False)
        self.assertEqual(len(contract(new, "v0.18.0", candidate=True)), 6)
        with self.assertRaises(ValueError):
            contract(new, "v0.18.0")
        self.assertIs(sync_manual_manifest(old, "0.17.0"), old)

    def test_base_release_does_not_acquire_unbuilt_assets(self):
        old = dict(manual_fields("0.17.0"), distribution="unsigned-manual", windows_qualified=True)
        new = sync_manual_manifest(old, "0.18.0")
        self.assertNotIn("additional_assets", new)
        self.assertEqual(len(contract(new, "v0.18.0", candidate=True)), 2)


if __name__ == "__main__":
    unittest.main()

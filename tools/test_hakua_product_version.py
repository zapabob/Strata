"""Changing the product version must retire every previous asset approval."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from bump_hakua_product_version import manual_fields, sync_manual_manifest
from release.manual_windows_gate import additional_names, contract


class ProductVersionTest(unittest.TestCase):
    def test_windows_only_bump_stays_windows_only_and_resets_both_approvals(self) -> None:
        old = dict(manual_fields("0.19.0"), distribution="unsigned-manual", windows_qualified=True,
                   manual_profile="windows-cuda135-glimmer", additional_assets_qualified=True,
                   additional_assets=["Strata-All-in-One-v0.19.0-windows-x64-cuda135.zip",
                                      "Strata-glimmer-v0.19.0-windows-x64-cuda135.exe"])
        self.assertIs(sync_manual_manifest(old, "0.19.0"), old)
        for change in ({"additional_assets": None}, {"engine_source_version": "0.18.1"},
                       {"additional_assets_qualified": 1}):
            bad = {**old, **change}
            if change.get("additional_assets", True) is None:
                del bad["additional_assets"]
            with self.subTest(change=change):
                reset = sync_manual_manifest(bad, "0.19.0")
                self.assertIs(reset["windows_qualified"], False)
                self.assertIs(reset["additional_assets_qualified"], False)
                self.assertEqual(reset["additional_assets"], old["additional_assets"])
        new = sync_manual_manifest(old, "0.20.0")
        self.assertEqual(new["additional_assets"], ["Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip",
                                                     "Strata-glimmer-v0.20.0-windows-x64-cuda135.exe"])
        self.assertIs(new["windows_qualified"], False)
        self.assertIs(new["additional_assets_qualified"], False)
        self.assertEqual(len(contract(new, "v0.20.0", candidate=True)), 4)
        with self.assertRaises(ValueError):
            contract(new, "v0.20.0")
        with self.assertRaises(ValueError):
            sync_manual_manifest(dict(old, manual_profile="unknown"), "0.20.0")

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

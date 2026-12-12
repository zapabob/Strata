"""Tests for the two-architecture Windows PrismML release checks."""
import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parent / "packaging"))
import package_prism_cuda as prism  # noqa: E402
import verify_hakua_assets as assets  # noqa: E402


class PrismRelease(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)

    def test_every_cuda_compilation_must_include_both_native_targets(self):
        compiler = self.root / "bin/nvcc.exe"
        compiler.parent.mkdir()
        compiler.touch()
        cache = [f"CMAKE_HOME_DIRECTORY:INTERNAL={self.root}", f"CMAKE_CUDA_COMPILER:FILEPATH={compiler}"]
        cache.extend(option[2:].replace("=", ":STRING=", 1) for option in prism.OPTIONS)
        (self.root / "CMakeCache.txt").write_text("\n".join(cache), encoding="utf-8")
        flags = "ggml-cuda -DGGML_CUDA_STANDARD_SM120 --generate-code=arch=compute_120,code=[compute_120,sm_120] "
        entries = [dict(file=f"kernel-{i}.cu", command=flags + prism.CUDA_FLAGS) for i in range(179)]

        def check():
            (self.root / "compile_commands.json").write_text(json.dumps(entries), encoding="utf-8")
            return prism.check_flags(self.root, self.root, self.root)

        self.assertEqual(check(), len(entries))
        for altered in (flags, flags.replace("sm_120", "sm_120a") + prism.CUDA_FLAGS,
                        flags.replace("GGML_CUDA_STANDARD_SM120", "UNKNOWN") + prism.CUDA_FLAGS):
            entries[-1]["command"] = altered
            with self.assertRaises(ValueError):
                check()

    def test_prism_zip_rejects_a_substituted_manifest(self):
        self.assertEqual(assets.PRISM_ROOT, prism.ADAPTER + "/")
        self.assertEqual(assets.PRISM_NAME, prism.ARCHIVE)
        path = self.root / prism.ARCHIVE
        with ZipFile(path, "w") as zf:
            zf.writestr(assets.PRISM_ROOT + "runtime.json", "{}")
        with self.assertRaisesRegex(ValueError, "Unapproved"):
            assets.verify_prism(path)

    def test_nsis_retry_requires_an_exact_patched_binary_and_recorded_digest(self):
        original = b"before TAURI_BUNDLE_TYPE_VAR_UNK after TAURI_BUNDLE_TYPE_VAR_NSS"
        packaged = original.replace(b"UNK", b"NSS")
        pin = hashlib.sha256(packaged).hexdigest()
        assets.verify_desktop_binary(original, packaged)
        assets.verify_desktop_binary(packaged, packaged, pin)
        with self.assertRaises(ValueError):
            assets.verify_desktop_binary(packaged, packaged, "0" * 64)
        with self.assertRaises(ValueError):
            assets.verify_desktop_binary(packaged, packaged + b"!", pin)
        with self.assertRaises(ValueError):
            assets.verify_desktop_binary(original, original, hashlib.sha256(original).hexdigest())
        with self.assertRaises(ValueError):
            assets.verify_desktop_binary(packaged, packaged)

    def test_zip_membership_and_content_are_checked_with_a_prefix(self):
        path = self.root / "test.zip"
        rows = [dict(path="file.dll", bytes=3, sha256=hashlib.sha256(b"abc").hexdigest())]

        def verify(data, extra=False):
            with ZipFile(path, "w") as zf:
                zf.writestr("runtime/index.json", "[]")
                zf.writestr("runtime/file.dll", data)
                if extra:
                    zf.writestr("runtime/unexpected.dll", b"")
            with ZipFile(path) as zf:
                assets.verify_files(zf, "runtime/index.json", rows, "runtime/")

        verify(b"abc")
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            verify(b"xyz")
        with self.assertRaisesRegex(ValueError, "size"):
            verify(b"ab")
        with self.assertRaisesRegex(ValueError, "Unexpected"):
            verify(b"abc", True)


if __name__ == "__main__":
    unittest.main()

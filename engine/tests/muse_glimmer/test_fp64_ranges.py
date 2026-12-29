import json
import unittest
from email.message import Message
from types import SimpleNamespace
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

import fp64_ranges as ranges
from fp64_ranges import check_headers, RangeRedirect, models


class Ranges(unittest.TestCase):
    def test_plan(self):
        sources = models()
        self.assertEqual(sum(len(m["files"]) for m in sources), 7)
        self.assertEqual(sum(len(m["counts"]) for m in sources), 25)

    def test_top_profile(self):
        pins = models("top")
        self.assertEqual(len(pins), 48)
        self.assertEqual(sum(len(m["files"]) for m in pins), 69)
        self.assertTrue(set(range(1, 11)) <= {m["rank"] for m in pins})
        self.assertEqual(sum(sum(m["counts"].values()) for m in pins), 40325)
        self.assertEqual({t for m in pins for t in m["counts"]}, set(ranges.TYPES))
        self.assertEqual(len({v[0] for v in ranges.TYPES.values()}), 37)
        self.assertEqual(sum(bool(s.get("metadata_only")) for m in pins for s in m["files"]), 1)
        self.assertTrue(all("sha256" in s for m in pins for s in m["files"]))
        files = {(m["repo"], m["revision"], f["file"]) for m in pins for f in m["files"]}
        for item in models():
            for part in item["files"]:
                self.assertIn((item["repo"], item["revision"], part["file"]), files)

    def test_bad_manifest(self):
        for path in ("../a.gguf", "/a.gguf", "s/./a.gguf", "s/../a.gguf", "s//a.gguf",
                     "s%2fa.gguf", "s/a.gguf?q=x", "http://evil/a.gguf", "C:\\a.gguf"):
            m = models("top")[0]
            m["files"][0]["file"] = path
            with self.subTest(path=path), self.assertRaises(ValueError):
                ranges.validate_pin(m, strict=True)
        for changes in (dict(sha256="1"), dict(size=30), dict(header=33),
                        dict(metadata_only=True), dict(header=True)):
            m = models("top")[0]
            m["files"][0].update(changes)
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                ranges.validate_pin(m, strict=True)
        m = models("top")[0]
        m["files"].reverse()
        with self.assertRaises(ValueError):
            ranges.validate_pin(m, strict=True)

    def test_top_manifest_pin(self):
        with TemporaryDirectory() as path:
            altered = Path(path) / "pins.json"
            pins = models("top")
            pins[0]["revision"] = "a" * 40
            altered.write_text(json.dumps(pins), encoding="utf8")
            with patch.object(ranges, "TOP", altered), self.assertRaisesRegex(ValueError, "manifest pin"):
                models("top")

    def test_top_body_pin_survives_rewritten_cache(self):
        # Re-hashing a different body in both the notes and the cache must not
        # be enough to promote it as a new reference.
        with TemporaryDirectory() as path:
            root = Path(path)
            blob = b"ABCX"
            record = dict(index=0, code=0, count=1, elements=1, bytes=len(blob))
            report = dict(profile="top", received=len(blob), elements=1, sha256=ranges.sha(blob),
                          samples=[dict(record, sha256=ranges.sha(blob))])
            (root / "windows.bin").write_bytes(blob)
            (root / "samples.json").write_text(json.dumps(report), encoding="utf8")
            with self.assertRaisesRegex(ValueError, "payload pin"):
                ranges.verify(root, [record], "top")
            self.assertFalse((root / "windows.txt").exists())
            with patch.object(ranges, "TOP_PAYLOAD", ranges.sha(blob)):
                with self.assertRaisesRegex(ValueError, "selection pin mismatch"):
                    ranges.verify(root, [record], "top")

    def test_header_only(self):
        m = next(x for x in models("top") if x["files"][0].get("metadata_only"))
        s = dict(m["files"][0], size=64, header=64)
        body = b"GGUF\x03\0\0\0" + bytes(56)
        s["sha256"] = ranges.sha(body)
        with patch.object(ranges, "partial", side_effect=[
                (body[:24], 64, 1), (body[24:], 64, 1)]) as get:
            self.assertEqual(ranges.read_prefix(m, s), (body, 64, 2))
            self.assertEqual([(r.args[2], r.args[3]) for r in get.call_args_list], [(0, 24), (24, 40)])
        with patch.object(ranges, "partial", return_value=(body[:24], 64, 1)):
            with self.assertRaises(ValueError):
                ranges.read_prefix(m, s)

    def test_sample_cache(self):
        with TemporaryDirectory() as path:
            root = Path(path)
            m = models("top")[0]
            r = dict(begin=m["files"][0]["header"]+512, bytes=4, file_size=m["files"][0]["size"], part=0)
            with patch.object(ranges, "partial", return_value=(b"ABCD", r["file_size"], 1)) as get:
                note, body = ranges.get_window(root, m, r)
                self.assertEqual((body, note["attempts"]), (b"ABCD", 1))
                self.assertEqual(ranges.get_window(root, m, r), (note, body))
                get.assert_called_once()
                entry, = root.glob("*.window")
                entry.write_bytes(entry.read_bytes()[:-1] + b"!")
                with self.assertRaisesRegex(ValueError, "cache hash mismatch"):
                    ranges.get_window(root, m, r)
                entry.write_bytes(b"changed")
                with self.assertRaises(ValueError):
                    ranges.get_window(root, m, r)
                get.assert_called_once()

    def response(self, status=206, cr="bytes 32-63/128", length="32"):
        h = Message()
        if cr:
            h["Content-Range"] = cr
        if length:
            h["Content-Length"] = length
        return SimpleNamespace(status=status, headers=h)

    def test_all_ranges(self):
        self.assertEqual(check_headers(self.response(), 32, 32, None), 128)
        for r in (self.response(status=200), self.response(cr=None), self.response(cr="bytes 32-63/*"),
                  self.response(cr="bytes 32-63/63"), self.response(cr="bytes 32-63/129"),
                  self.response(cr="bytes 0-31/128"), self.response(cr="bytes 32-62/128"),
                  self.response(length=None), self.response(length="31"), self.response(length="33")):
            with self.assertRaises(ValueError):
                check_headers(r, 32, 32, 128)
        for k, v in [("Content-Range", "bytes 32-63/128"), ("Content-Length", "32"),
                     ("Content-Encoding", "gzip"), ("Transfer-Encoding", "chunked")]:
            r = self.response()
            r.headers[k] = v
            with self.assertRaises(ValueError):
                check_headers(r, 32, 32, 128)

    def test_redirects(self):
        for url in ("http://huggingface.co/foo", "https://fakehf.co/foo",
                    "https://hf.co.invalid/foo", "https://name@huggingface.co/",
                    "https://huggingface.co:8080/"):
            with self.assertRaises(ValueError):
                RangeRedirect().redirect_request(None, None, 302, None, None, url)


if __name__ == "__main__":
    unittest.main()

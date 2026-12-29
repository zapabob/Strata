import unittest
from email.message import Message
from types import SimpleNamespace
from fp64_ranges import check_headers, RangeRedirect, models


class Ranges(unittest.TestCase):
    def test_plan(self):
        sources = models()
        self.assertEqual(sum(len(m["files"]) for m in sources), 7)
        self.assertEqual(sum(len(m["counts"]) for m in sources), 25)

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

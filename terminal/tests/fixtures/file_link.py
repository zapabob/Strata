"""Exercise lstat on real symlinks, or just its file-type contract on restricted Windows hosts."""

from contextlib import contextmanager
import os
from pathlib import Path
import stat
from unittest import mock


@contextmanager
def file_link(link: Path, target: Path):
    try:
        link.symlink_to(target)
    except OSError as exc:
        if os.name != "nt" or getattr(exc, "winerror", None) != 1314:
            raise
        # No symlink privilege. Keep a real, readable target and report S_IFLNK only
        # to the non-following lookup. A regression from lstat to stat must still fail.
        link.hardlink_to(target)
        try:
            if not link.samefile(target):
                raise AssertionError("hard link target mismatch")
            original = Path.lstat
            observed = []

            def lstat(path):
                info = original(path)
                if path != link:
                    return info
                observed.append(path)
                return os.stat_result((stat.S_IFLNK | stat.S_IMODE(info.st_mode), *info[1:]))

            with mock.patch.object(Path, "lstat", lstat):
                yield
            if not observed:
                raise AssertionError("linked input never checked with lstat")
        finally:
            link.unlink()
    else:
        try:
            if not link.is_symlink() or not link.samefile(target):
                raise AssertionError("symlink target mismatch")
            yield
        finally:
            link.unlink()

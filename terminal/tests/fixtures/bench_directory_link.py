"""Exercise real link rejection on Windows hosts without the symlink privilege."""

from contextlib import contextmanager
import os
from pathlib import Path


@contextmanager
def directory_link(link: Path, target: Path):
    if os.name == "nt":
        # A directory junction has the directory bit set and requires no elevation.
        import _winapi

        _winapi.CreateJunction(str(target.absolute()), str(link.absolute()))
        try:
            if not link.samefile(target):
                raise AssertionError("junction target mismatch")
            yield
        finally:
            link.rmdir()
    else:
        link.symlink_to(target, target_is_directory=True)
        try:
            yield
        finally:
            link.unlink()

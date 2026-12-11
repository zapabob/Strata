"""Freeze a verified Hakua Windows pair, or compare a public download to the local receipt."""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "terminal"))
from strata_control import engine_component, q38_release, signing  # noqa: E402


def sha(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def verify_dense(path: Path) -> None:
    """Require the exact pinned Q38 release and verify each signed entry without extracting it."""
    with ZipFile(path) as zf:
        manifest_name = engine_component.MANIFEST
        if zf.getinfo(manifest_name).file_size > 1048576:
            raise ValueError("Oversized component manifest")
        manifest = json.loads(zf.read(manifest_name))
        payload = engine_component.signing_payload(manifest)
        pin = q38_release.PIN
        if hashlib.sha256(payload).hexdigest() != pin["payload_sha256"] or manifest["shape"] != "qwen38_dense":
            raise ValueError("Unexpected Q38 payload")
        signing.verify_bytes(dict([signing.parse_public(pin["key"])]), payload, manifest["signature"])
        if sorted(zf.namelist()) != sorted([manifest_name, *(row["path"] for row in manifest["files"])]):
            raise ValueError("Unexpected or duplicate component file")
        for row in manifest["files"]:
            name = row["path"]
            if zf.getinfo(name).file_size != row["bytes"]:
                raise ValueError(f"Incorrect size for {name}")
            with zf.open(name) as stream:
                if hashlib.file_digest(stream, "sha256").hexdigest() != row["sha256"]:
                    raise ValueError(f"Incorrect SHA-256 for {name}")


def verify_desktop(setup: Path, extracted: Path, public_dist: Path | None) -> None:
    """Compare the NSIS extraction with the actual Windows release staging tree."""
    root = Path(__file__).resolve().parents[2]
    tauri = root / "app/desktop/src-tauri"
    config = json.loads((tauri / "tauri.conf.json").read_text(encoding="utf-8"))
    expected = {}
    for source, destination in config["bundle"]["resources"].items():
        path = public_dist if public_dist and destination == "host/dist" else tauri / source
        if path.is_file():
            expected[destination] = path
        elif path.is_dir():
            for f in path.rglob("*"):
                if f.is_file():
                    expected[destination + "/" + f.relative_to(path).as_posix()] = f
        else:
            raise ValueError(f"Missing staging path {path}")
    bootstrap = {"$PLUGINSDIR/" + s for s in (
        "NSISdl.dll", "StartMenu.dll", "System.dll", "modern-wizard.bmp",
        "nsDialogs.dll", "nsExec.dll", "nsis_tauri_utils.dll")}
    bootstrap.update({"uninstall.exe", "strata-desktop.exe"})
    files = {f.relative_to(extracted).as_posix() for f in extracted.rglob("*") if f.is_file()}
    if files != set(expected) | bootstrap:
        raise ValueError(f"Unexpected NSIS file list: {sorted(files ^ (set(expected) | bootstrap))[:8]}")

    def compare(name: str) -> None:
        if sha(expected[name]) != sha(extracted / name):
            raise ValueError(f"NSIS changed {name}")

    with ThreadPoolExecutor(max_workers=5) as pool:
        list(pool.map(compare, expected))
    # Tauri sets the bundle identifier while packaging and restores the build output afterwards.
    original = (setup.parents[2] / "strata-desktop.exe").read_bytes()
    marker = b"TAURI_BUNDLE_TYPE_VAR_UNK"
    packaged = (extracted / "strata-desktop.exe").read_bytes()
    if original.count(marker) != 1 or packaged != original.replace(marker, b"TAURI_BUNDLE_TYPE_VAR_NSS"):
        raise ValueError("Unexpected desktop binary or NSIS marker")
    print(f"Verified {len(expected)} resources and desktop with only the NSIS marker changed")


def verify(directory: Path, installer: Path | None, receipt: Path | None) -> None:
    tag = "v0.11.15a"
    setup = directory / f"Strata-{tag}-windows-x64-setup.exe"
    dense = directory / f"Strata-Q38-Dense-{tag}-windows-x64-cuda13.zip"
    sums = directory / "SHA256SUMS"
    if installer is not None and (installer.samefile(setup) or sha(installer) != sha(setup)):
        raise ValueError("Supply the original, separately verified NSIS build output")
    verify_dense(dense)
    expected = "".join(f"{sha(p)}  {p.name}\n" for p in (setup, dense)).encode("ascii")
    if installer is not None:
        with sums.open("xb") as stream:
            stream.write(expected)
    elif receipt is None or receipt.samefile(sums) or receipt.read_bytes() != expected or sums.read_bytes() != expected:
        raise ValueError("Downloaded artifacts or checksums differ from the frozen receipt")
    print(expected.decode("ascii"), end="")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--freeze-from", type=Path, help="Original NSIS build, after comparing the extracted application")
    mode.add_argument("--against", type=Path, help="Local, previously frozen SHA256SUMS")
    parser.add_argument("--extracted", type=Path, help="Fresh 7-Zip extraction of the setup file")
    parser.add_argument("--public-dist", type=Path, help="Frozen public host/dist used for this build")
    args = parser.parse_args()
    if args.freeze_from is not None:
        if args.extracted is None:
            parser.error("--freeze-from requires --extracted")
        verify_desktop(args.freeze_from.resolve(), args.extracted, args.public_dist)
    verify(args.directory, args.freeze_from, args.against)

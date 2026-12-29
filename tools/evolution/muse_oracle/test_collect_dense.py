"""CPU-only checks. No native executable, public data or real GPU is used."""

from __future__ import annotations

import json
import struct
import subprocess
from contextlib import contextmanager
from pathlib import Path
from typing import Any, Iterator

import pytest

import collect_dense as dense

# Reverse SMI order to catch the use of a management index as a CUDA ordinal.
SMI = (
    "0, NVIDIA GeForce RTX 5060 Ti, 00000000:04:00.0, GPU-11111111-1111-1111-1111-111111111111\n"
    "1, NVIDIA GeForce RTX 3080, 00000000:01:00.0, GPU-22222222-2222-2222-2222-222222222222\n"
)


class Native:
    """Synthetic process boundary with tiny, position-dependent data."""

    def __init__(self, root: Path) -> None:
        self.root = root
        self.run = root / "collection"
        self.model = root / "model.gguf"
        self.calls: list[str] = []
        self.prefixes: list[list[int]] = []
        self.lock = False
        self.corrupt = ""
        self.args = ["--run", str(self.run)]
        for key in (*dense.TOOLS, "smi"):
            path = self.model if key == "model" else root / f"{key}.exe"
            path.write_bytes(key.encode())
            self.args.extend([f"--{key}", str(path), f"--{key}-sha256", dense.sha(path)])

    @contextmanager
    def model_io(self) -> Iterator[None]:
        assert not self.lock
        self.lock = True
        try:
            yield
        finally:
            self.lock = False

    def audit(self, target: str = "results") -> int:
        return dense.main(["audit", *self.args, "--out", str(self.root / target),
                           "--manifest-sha256", dense.sha(self.run / "manifest.json")])

    def __call__(self, argv: list[str], **kwargs: Any) -> subprocess.CompletedProcess:
        assert not self.lock
        tool = Path(argv[0]).stem
        self.calls.append(tool)
        env, out = kwargs["env"], kwargs["stdout"]
        assert env["CUDA_DEVICE_ORDER"] == "PCI_BUS_ID"
        assert "CUDA_VISIBLE_DEVICES" not in env and "STRATA_MUSE_LOGIT_CORR_FILE" not in env
        rc = 0
        if tool == "smi":
            out.write(SMI.encode())
        elif tool == "engine":
            assert argv[1:3] == ["--family", "muse-glimmer"]
            for flag, value in (("--qsa-index", "off"), ("--engram-dtype", "off"),
                                ("--reserve-mib", "1536"), ("--ram-budget-mib", "12288"), ("--ctx", "128")):
                assert argv[argv.index(flag) + 1] == value
            tokens = argv[argv.index("--tokens") + 1]
            if self.corrupt == "model":
                self.model.write_bytes(b"changed")
            if "--trace-logits" in argv:
                assert tokens == "11,22,33,4,5,6" and argv[argv.index("--n") + 1] == "0"
                directory = Path(env[dense.DUMP])
                assert directory == self.run / ("gpu" + argv[argv.index("--device") + 1])
                assert not list(directory.iterdir())
                for i in range(6):
                    for layer in range(dense.LAYERS):
                        (directory / f"step{i}_layer{layer}.f32").write_bytes(bytes(4 * dense.HIDDEN))
                Path(argv[-1]).write_bytes(bytes(6 * 4 * dense.VOCAB))
                out.write(b"trace: 6 rows\n")
            else:
                assert dense.DUMP not in env and tokens == "11,22,33" and argv[-1] == "4"
                out.write(b"gen: 4 5 6 7\n" if argv[argv.index("--device") + 1] == "0" else b"gen: 9 8 7 6\n")
        elif tool == "cpu":
            assert dense.DUMP not in env
            ids = list(map(int, argv[3:]))
            self.prefixes.append(ids)
            with Path(argv[2]).open("xb") as trace:
                for i in range(len(ids)):
                    trace.write(bytes(4 * (dense.LAYERS + 1) * dense.HIDDEN))
                    scores = [0.0] * dense.VOCAB
                    scores[[1, 2, 4, 8, 6, 7][i]] = 1
                    if i == 2:
                        scores[5] = 1  # The lower tied ID wins.
                    if i == 5 and ids[4] == 8:
                        scores[9] = 2  # A later matching ID must not rejoin the teacher.
                    trace.write(struct.pack(f"<{dense.VOCAB}f", *scores))
        else:
            assert tool == "oracle" and dense.DUMP not in env
            assert argv[4:6] == ["3", "4"]
            assert argv[6::3] == ["--cuda", "--cuda", "--cpu"]
            assert [Path(p) for p in argv[8::3]] == [self.run / label for label in dense.SOURCES]
            index = int(argv[1])
            rc = 3 if index == 0 else 0
            folder = Path(argv[3])
            folder.mkdir()
            card = dense.cards(SMI)[index]
            out.write(f"gpu={index} name={card['name']} pci={card['pci']} sm=86\n".encode())
            for name in ("COMPLETE", "inventory.csv", "layers.csv", "layer_totals.csv",
                         "greedy.csv", "logits.csv"):
                (folder / name).write_text("sample", encoding="ascii")
            (folder / "summary.txt").write_text(f"all_ids_match={int(rc == 0)}", encoding="ascii")
            (folder / "teacher.f64").write_bytes(bytes(6 * dense.VOCAB * 8))
            if self.corrupt == "trace":
                (self.run / "gpu0" / "gen.txt").write_bytes(b"changed")
        return subprocess.CompletedProcess(argv, rc)


@pytest.fixture
def native(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Native:
    fake = Native(tmp_path)
    monkeypatch.setenv("CUDA_VISIBLE_DEVICES", "9")
    monkeypatch.setenv("STRATA_MUSE_LOGIT_CORR_FILE", "not-permitted")
    monkeypatch.setenv(dense.DUMP, "stale")
    monkeypatch.setattr(dense, "LAYERS", 2)
    monkeypatch.setattr(dense, "HIDDEN", 3)
    monkeypatch.setattr(dense, "VOCAB", 40)
    monkeypatch.setattr(dense, "model_io", fake.model_io)
    monkeypatch.setattr(subprocess, "run", fake)
    return fake


def test_collect_and_audit(native: Native) -> None:
    assert dense.main(["collect", *native.args]) == 0
    assert native.prefixes == [[11, 22, 33, 4, 5, 6], [11, 22, 33, 4, 8], [11, 22, 33, 4, 8, 6]]
    manifest = json.loads((native.run / "manifest.json").read_text())
    assert manifest["generated"] == {"cpu": [4, 8, 6, 9], "gpu0": [4, 5, 6, 7], "gpu1": [9, 8, 7, 6]}
    assert manifest["devices"][0]["index"] == "1"
    assert native.audit() == 3
    assert native.calls == ["smi", "engine", "engine", "engine", "engine", "cpu", "cpu", "cpu",
                            "smi", "oracle", "oracle"]
    report = json.loads((native.root / "results" / "audit.json").read_text())
    assert report["exit_codes"] == [3, 0]
    assert dense.main(["collect", *native.args]) == 2
    assert native.audit() == 2


def test_reject_tampering_at_each_boundary(native: Native) -> None:
    assert dense.main(["collect", *native.args]) == 0
    native.corrupt = "trace"
    assert native.audit() == 2
    assert not (native.root / "results" / "audit.json").exists()
    assert native.calls.count("oracle") == 1
    assert native.audit("other") == 2
    assert not (native.root / "other").exists()


def test_model_drift_is_terminal(native: Native) -> None:
    native.corrupt = "model"
    assert dense.main(["collect", *native.args]) == 2
    assert native.calls == ["smi", "engine"]
    assert not (native.run / "manifest.json").exists()


def test_reject_alias_and_invalid_identity(native: Native) -> None:
    args = list(native.args)
    args[args.index("--cpu") + 1] = args[args.index("--engine") + 1]
    assert dense.main(["collect", *args]) == 2 and not native.calls
    for pattern in ("04:00", "GPU-11111111-1111-1111-1111-111111111111"):
        replacement = "01:00" if pattern == "04:00" else pattern.replace("1", "2")
        with pytest.raises(ValueError, match="duplicate"):
            dense.cards(SMI.replace(pattern, replacement))
    for text in ("gen: 1 2 -1 4", "gen: 40 0 1 2", "gen: 0 1", "gen: 1 2 3 4\ngen: 1 2 3 4"):
        with pytest.raises(ValueError):
            dense.generated(text, 4)

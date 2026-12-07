# PR draft (prepared, NOT pushed) — upstream Niko1221/Strata

- Source branch (local only): `benchmark/sha256-pinning` (worktree `C:\Users\downl\.local\share\opencode\worktree\6ac03e\sha256-pinning`, based on upstream/main `209be8e61`)
- Follow-up to: fork-side benchmark PR #8368 comment (SHA256 pinning proposal), split out per CONTRIBUTING "one problem per PR"
- Area prefix: `[Benchmark]` (CONTRIBUTING's area list; the tool is the benchmark-build preparation tool — the task's "[Engine] or [TUI]" suggestion predates checking CONTRIBUTING's actual areas)

---

## Title

```
[Benchmark] qwen4_split_gguf: print sha256_pins for the source and the trunk view
```

## Body

```markdown
**Problem**

The trunk view that a benchmark build uses is written by `tools/qwen4_split_gguf.py`, but the tool's
output records only a tensor count. Nothing names the exact bytes of the trunk view or of the source
file it was cut from, so a report that refers to one file cannot be checked against the file a later
run of the split produces (a size or an mtime says nothing about the bytes).

**Result**

After the writer closes, the tool hashes both files - the source as given with `--gguf` (shard 1) and
the trunk view as written with `--out` - each streamed in 1 MiB chunks, and prints one JSON summary as
the last stdout line:

```json
{"sha256_pins": {"output": "<64 hex>", "source": "<64 hex>"}}
```

so a benchmark or a report can pin the exact bytes of both files. The human-readable output is
unchanged; `terminal/setup.py` runs this tool without reading its stdout, so nothing else is affected.

**Approach**

One small helper, `sha256_of()`, streams the file through `hashlib.sha256()` in 1 MiB chunks (the same
pattern as `tools/mtp_fetch.py`, which pins downloads the same way). Both files are hashed once, after
the output is complete. The last-stdout-line JSON contract is documented in the tool's docstring, which
is also its help text.

**Limits**

- The tree has no run-config generation path for this tool (`setup.py` runs it and stamps the result
  with `prepared_files`), so there is no config to write `sha256_pins` into; this PR only makes the
  pins available on stdout.
- The pin covers the file given with `--gguf` only. A multi-shard source's other shard is not hashed
  (the tool reads only shard 1).
- Follow-up proposed on PR #8368; measured numbers and benchmark results stay there.

**Validation (performed)**

- `pytest terminal/tools/test_qwen4_split_gguf.py -v` → `2 passed` (Windows 11 x64, Python 3.12.10,
  numpy 2.2.6, upstream/main `209be8e61` + this change). New case `test_sha256_pins`: a tiny synthetic
  `qwen4exp` file, the tool's last stdout line parsed as JSON, both pins compared against independent
  whole-read hashes.
- `pytest terminal/tools/test_setup_qwen4.py terminal/tools/test_setup_control_argv.py
  terminal/tools/test_qwen4_split_gguf.py` → `96 passed` (the tool-executing path this change can
  reach; setup.py does not parse the tool's stdout, and these confirm it).
- `python tools/check --only py-tools` (the full `terminal/tools` + `tools` glob) **was not completed
  on the preparation PC**: one file fails collection on a local `transformers`/`huggingface-hub`
  version mismatch (pre-existing, unrelated), and the remainder stopped mid-run without a summary.
  Run the full `py-tools` step (or `python tools/check`) on a clean checkout / let upstream CI's
  Checks workflow run it before merge.

**Not run**

- The whole `python tools/check` (host, cmake-cpu, snapshot, docs steps) - this change reaches only
  `py-tools`; record the full run before merge.
- Real-model runs of the split (tens of GB): the tool change is exercised by the synthetic-fixture
  tests; the hashes' correctness against a real shard is implied by `hashlib` and not separately
  measured.
```

---

## Commit (already on the local branch, not pushed)

Subject: `[Benchmark] qwen4_split_gguf: print sha256_pins for the source and the trunk view`
Commit: `352032ed3146c5cceb574085f153ff6d45516a12` (single commit on `benchmark/sha256-pinning`,
base `209be8e612f987e3f1ccb76f74e2dd16368106eb` = upstream/main at prep time; 2 files, +43/-1)

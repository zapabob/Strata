"""Build and stage the reviewed PrismML sources for both Windows CUDA cards."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = "1965755ceee6738b9a04ceaf5d30e6305d6ccd00"
TREE = "ae33fd73e8811fd0def3f13488c6942848ac5138"
ARCHIVE = "Strata-PrismML-0.4.1-v0.11.15a-windows-x64-cuda13-sm86-sm120.zip"
ADAPTER = "local-backends/prism-sm86-sm120"
IDENTITY = "prism-0.4.1-1965755c-cuda135-sm86-sm120"
OLD_PIN = "9c729c73eb050dc466203fe149a27acd5be48763a33ea2c5d2b89f78e4ddcbaa"
CUDA_FLAGS = "--generate-code=arch=compute_86,code=sm_86"
OPTIONS = [
    "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
    "-DCMAKE_CUDA_ARCHITECTURES=120", "-DGGML_CUDA_STANDARD_SM120=ON", f"-DCMAKE_CUDA_FLAGS={CUDA_FLAGS}",
    "-DGGML_CUDA=ON", "-DGGML_NATIVE=OFF", "-DGGML_OPENMP=ON", "-DGGML_CCACHE=OFF",
    "-DLLAMA_BUILD_TESTS=OFF", "-DLLAMA_BUILD_EXAMPLES=OFF", "-DLLAMA_BUILD_APP=OFF",
    "-DLLAMA_BUILD_UI=OFF", "-DLLAMA_USE_PREBUILT_UI=OFF", "-DLLAMA_OPENSSL=OFF", "-DLLAMA_BUILD_SERVER=ON",
    "-DBUILD_SHARED_LIBS=ON", "-DGGML_CUDA_FA_ALL_QUANTS=OFF",
]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def check_source(source):
    def git(*cmd):
        return subprocess.check_output(["git", "-C", str(source), *cmd])

    require(git("rev-parse", "HEAD").decode().strip() == SOURCE, "Unexpected PrismML source")
    require(git("rev-parse", "HEAD^{tree}").decode().strip() == TREE, "Wrong source tree")
    require(not git("status", "--porcelain"), "PrismML source must be clean")
    entries = git("ls-files", "--stage", "-z").rstrip(b"\0").split(b"\0")
    require(len(entries) == 3590, "Unexpected source inventory")
    for entry in entries:
        fields, name = entry.split(b"\t", 1)
        mode, expected, _ = fields.split()
        file = source / name.decode()
        require(mode.startswith(b"100") and not file.is_symlink(), "Unexpected link or submodule")
        data = file.read_bytes()
        actual = hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()
        require(actual == expected.decode(), f"Different checkout bytes for {name!r}")
    return len(entries)


def check_flags(source, build, toolkit):
    # This is the API sidecar. Never ship an unpinned download or a stale UI.
    for directory in (source, build):
        require(not (directory / "tools/ui/dist/index.html").exists(), "Use a clean build without embedded UI assets")
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    settings = dict(re.findall(r"^([A-Za-z0-9_]+):\w+=(.*)$", cache, re.M))
    require(Path(settings["CMAKE_HOME_DIRECTORY"]).resolve() == source, "Build used a different source")
    require(Path(settings["CMAKE_CUDA_COMPILER"]).samefile(toolkit / "bin/nvcc.exe"), "Different CUDA compiler")
    for option in OPTIONS:
        key, value = option[2:].split("=", 1)
        require(settings.get(key) == value, f"Expected {option}")
    commands = json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
    cuda = [r for r in commands if r["file"].lower().endswith(".cu")]
    require(len(cuda) == len({r["file"] for r in cuda}) == 179, "Unexpected CUDA compilation unit inventory")
    for row in cuda:
        command = row["command"]
        require(set(re.findall(r"\bsm_\d+[a-z]?\b", command)) == {"sm_86", "sm_120"},
                "Every CUDA compilation unit needs native code for both SMs")
        if "ggml-cuda" in command:
            require("GGML_CUDA_STANDARD_SM120" in command, "Missing the reviewed standard SM120 patch")
    return len(cuda)


def build_server(source, build, cuda):
    env = {**os.environ, "CUDA_PATH": str(cuda), "CUDAToolkit_ROOT": str(cuda)}
    env["PATH"] = os.pathsep.join([str(cuda / "bin"), str(cuda / "bin/x64"), env["PATH"]])
    # The reviewed build option keeps standard sm_120 instead of sm_120a. Add Ampere
    # explicitly to NVCC so both architectures also reach the non-GGML compilation unit.
    subprocess.run(["cmake", "-S", source, "-B", build, "-G", "Ninja",
                    f"-DCMAKE_CUDA_COMPILER={cuda / 'bin/nvcc.exe'}", *OPTIONS], env=env, check=True)
    check_flags(source, build, cuda)
    subprocess.run(["cmake", "--build", build, "--target", "llama-server", "--parallel", "5"], env=env, check=True)


def stage(source, build, cuda, out, old, cuobjdump):
    count = check_source(source)
    units = check_flags(source, build, cuda)
    require(sha(old / "runtime.json") == OLD_PIN, "Need the approved PrismML 0.4.1 staging archive")
    prior = json.loads((old / "runtime.json").read_bytes())
    prior_files = {f["path"]: f["sha256"] for f in prior["files"]}
    dest = out / ADAPTER
    dest.mkdir(parents=True, exist_ok=False)
    for name in ("llama-server.exe", "llama-server-impl.dll", "llama-common.dll", "llama.dll",
                 "ggml-base.dll", "ggml-cpu.dll", "ggml-cuda.dll", "ggml.dll", "mtmd.dll"):
        shutil.copyfile(build / "bin" / name, dest / name)
    for name in ("cublas64_13.dll", "cublasLt64_13.dll", "cudart64_13.dll"):
        shutil.copyfile(cuda / "bin/x64" / name, dest / name)
    for name in ("MSVCP140.dll", "VCOMP140.DLL", "VCRUNTIME140.dll", "VCRUNTIME140_1.dll",
                 "source-patch.diff", "spin8_backend_sm120.patch", "qwen35_absent_mtp.patch"):
        require(sha(old / name) == prior_files[name], f"Changed dependency {name}")
        shutil.copyfile(old / name, dest / name)
    shutil.copyfile(source / "LICENSE", dest / "LICENSE.txt")
    for name in ("LICENSE-jsonhpp", "yukon-cudafast"):
        shutil.copyfile(source / "licenses" / name, dest / f"{name}.txt")
    notices = ROOT / "app/desktop/src-tauri/resources/notices"
    for name in ("NVIDIA-EULA.txt", "NVIDIA-LICENSE.txt", "Microsoft-Visual-C-Runtime-2015-2022.docx"):
        shutil.copyfile(notices / name, dest / name)

    listing = subprocess.check_output([cuobjdump, "--list-elf", dest / "ggml-cuda.dll"]).decode(errors="replace")
    architectures = set(re.findall(r"sm_\d+[a-z]?", listing))
    require(architectures == {"sm_86", "sm_120"}, f"Unexpected cubins {architectures}")
    common = subprocess.check_output([cuobjdump, "--list-elf", dest / "llama-common.dll"]).decode(errors="replace")
    require(set(re.findall(r"sm_\d+[a-z]?", common)) == architectures, "Unexpected common CUDA cubins")
    listing = "ggml-cuda.dll\n" + listing + "\nllama-common.dll\n" + common
    (out / "prism-cubins.txt").write_text(listing, encoding="utf-8")
    exe = dest / "llama-server.exe"
    minimal = {**os.environ, "PATH": str(Path(os.environ["SystemRoot"]) / "System32")}
    version = subprocess.check_output([exe, "--version"], cwd=dest, env=minimal, stderr=subprocess.STDOUT,
                                      timeout=60).decode(errors="replace")
    require(SOURCE[:7] in version, "Wrong server revision")
    help_text = subprocess.check_output([exe, "--help"], cwd=dest, env=minimal,
                                        stderr=subprocess.STDOUT, timeout=60).decode(errors="replace")
    types = ["f16", "bf16", "q8_0", "q4_0"]
    require(all(t in help_text for t in types), "KV capability mismatch")
    metadata = dict(prior["source"], dirty=False, gitStatusReportedDirty=False,
                    byteVerification=dict(sourceCommit=SOURCE, sourceTree=TREE, trackedFiles=count,
                                          exactRawOverrides=0, verified=True))
    compiler = subprocess.check_output([cuda / "bin/nvcc.exe", "--version"]).decode()
    toolkit = re.search(r"release ([0-9.]+),", compiler).group(1)
    require(toolkit == "13.5", "Unexpected CUDA Toolkit")
    files = [dict(path=p.name, bytes=p.stat().st_size, sha256=sha(p)) for p in sorted(dest.iterdir())]
    record = dict(schema=1, backend="prism", version="0.4.1", id=IDENTITY, source=metadata,
                  target="windows-x86_64-cuda13-sm86-sm120", privateCandidate=False, releaseQualified=False,
                  build=dict(device="cuda", cudaCubins=["sm_86", "sm_120"], cudaToolkit=toolkit,
                             cudaUnits=units, jobs=5, options=OPTIONS),
                  cacheTypes=types, cacheTypesK=types, cacheTypesV=types, files=files)
    manifest = dest / "runtime.json"
    manifest.write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8", newline="\n")
    print("Runtime manifest SHA-256", sha(manifest), flush=True)
    with ZipFile(out / ARCHIVE, "x", compression=ZIP_DEFLATED, compresslevel=5) as archive:
        for file in sorted(dest.iterdir()):
            archive.write(file, file.relative_to(out).as_posix())
    print(sha(out / ARCHIVE), ARCHIVE)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("source", "build", "cuda", "out"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("--compile", action="store_true")
    parser.add_argument("--old", type=Path, default=ROOT / "app/desktop/src-tauri/resources/local-backends/prism")
    parser.add_argument("--cuobjdump", default="cuobjdump.exe")
    args = parser.parse_args()
    src, build_dir, toolkit_dir = args.source.resolve(), args.build.resolve(), args.cuda.resolve()
    require(not build_dir.is_relative_to(src), "Keep build outputs outside the clean checkout")
    if args.compile:
        check_source(src)
        build_server(src, build_dir, toolkit_dir)
    stage(src, build_dir, toolkit_dir, args.out.resolve(), args.old.resolve(), args.cuobjdump)

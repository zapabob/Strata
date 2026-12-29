"""Pure checks shared by explicit Hub discovery and the isolated download worker."""

from __future__ import annotations

import re
import urllib.parse

HF_ORIGIN = "https://huggingface.co"
REPO = re.compile(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+\Z")


_QUANT = re.compile(r"(?:^|[-_.])((?:UD-)?(?:IQ\d[A-Z0-9_]*|Q\d[A-Z0-9_]*|BF16|F16|F32|MXFP4|NVFP4|TQ[12]_0))(?=[-_.]|$)", re.I)


def quant_from_file(name: object) -> str | None:
    """The quantization a GGUF file name carries (Q4_K_M, UD-Q4_K_XL, IQ3_XXS...), upper-cased, or None."""
    base = str(name or "").split("/")[-1]
    base = re.sub(r"\.gguf$", "", base, flags=re.I)
    base = re.sub(r"-\d{5}-of-\d{5}$", "", base)
    found = _QUANT.search(base)
    return found.group(1).upper() if found else None


def resolve_gguf(repo: str, revision: str, name: str) -> str:
    """Only public model files at a fixed Hub revision can become download sources."""
    if not REPO.fullmatch(repo) or not re.fullmatch(r"[a-f0-9]{40}", revision):
        raise ValueError("Invalid Hub repository or revision.")
    for part in (repo + "/" + name).split("/"):
        if (not part or part.endswith((".", " ")) or re.search(r'[\\:*?"<>|\x00-\x1f]', part)
                or re.match(r"^(con|prn|aux|nul|com\d|lpt\d)(?:\.|$)", part, re.I)):
            raise ValueError("Invalid Hub file name.")
    if not name.lower().endswith(".gguf") or not quant_from_file(name):
        raise ValueError("Select a GGUF quantization.")
    return f"{HF_ORIGIN}/{repo}/resolve/{revision}/{urllib.parse.quote(name)}"

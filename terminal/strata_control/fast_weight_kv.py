"""Cleanroom MIT helper for O(1) Fast-Weight KV-Cache + Fail-Closed SPILL across all engines."""
from __future__ import annotations

VALID_MODES = ("off", "auto", "strict")


def normalize_fast_weight_mode(raw: str | None) -> str:
    if not raw:
        return "off"
    s = str(raw).strip().lower()
    if s in ("1", "true", "on", "auto"):
        return "auto"
    if s in ("2", "strict"):
        return "strict"
    return "off"


def fast_weight_kv_args(
    mode: str | None = None,
    budget_mib: int | None = None,
    anchors: int | None = None,
    fail_closed_spill: bool = True,
) -> list[str]:
    norm = normalize_fast_weight_mode(mode)
    if norm == "off":
        return []
    out = ["--fast-weight-kv", norm]
    if budget_mib is not None and int(budget_mib) > 0:
        out.extend(["--fast-weight-kv-mib", str(int(budget_mib))])
    if anchors is not None and int(anchors) > 0:
        out.extend(["--fast-weight-anchors", str(int(anchors))])
    if not fail_closed_spill:
        out.append("--no-fast-weight-spill")
    return out


def fast_weight_kv_env(
    mode: str | None = None,
    budget_mib: int | None = None,
    anchors: int | None = None,
    fail_closed_spill: bool = True,
) -> dict[str, str]:
    norm = normalize_fast_weight_mode(mode)
    if norm == "off":
        return {}
    env = {"STRATA_FAST_WEIGHT_KV": norm}
    if budget_mib is not None and int(budget_mib) > 0:
        env["STRATA_FAST_WEIGHT_KV_MIB"] = str(int(budget_mib))
    if anchors is not None and int(anchors) > 0:
        env["STRATA_FAST_WEIGHT_ANCHORS"] = str(int(anchors))
    env["STRATA_FAST_WEIGHT_SPILL"] = "1" if fail_closed_spill else "0"
    return env

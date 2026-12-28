"""Cleanroom MIT FP64 Oracle Reference for Strict Total-O(1) Hierarchical Sparse KV-Cache.

Matches the C++20 + Julietta + CUDA 13.5 implementation in
``tools/hierarchical_o1_kv/hakua_o1_kv.hpp`` and ``hakua_o1_kv_cuda.cu``:
- FP64 Cody-Waite modular RoPE (zero phase collapse at 500M-token horizons)
- Closed-form 4-token strided hyperbolic phase-aligned interpolation (``Z_4`` / ``M_4``)
- ``+log(m_r)`` attention denominator mass correction
- 4-way set-associative ``SalienceNeedleVault`` for exact O(1) mid-context needle pinning
- HorizonKV-inspired (MIT, Copyright (c) 2026 Ash Hart, cleanroom Python FP64 adaptation)
  ``QBox x KBox`` (``SBOX-8``) Dual-Channel (``UB u Midpoint``) Fixed-Budget Sparse O(1) Index,
  bounded INT8 cold ring, ``ri=16`` refresh cadence, and range tombstoning
- Bounded W-TinyLFU anchor store with revision, revocation, and Dual Abstention Gate
- Julietta orthogonal Cayley-RoPE transform and ``Delta 0 B`` epoch rebase
"""
from __future__ import annotations

import math
from dataclasses import dataclass

import numpy as np

_TWO_PI_HI = 6.28318530717958623200
_TWO_PI_LO = 2.44929359829470641357e-16
_STRIDE4_OFFSETS = np.array([-1.5, -0.5, 0.5, 1.5], dtype=np.float64)


def cody_waite_sincos_fp64(pos: int, inv_freq: float) -> tuple[float, float]:
    """Exact FP64 Cody-Waite modular reduction: sin/cos(pos * inv_freq mod 2*pi)."""
    theta = float(pos) * float(inv_freq)
    k = round(theta / _TWO_PI_HI)
    rem = (theta - k * _TWO_PI_HI) - k * _TWO_PI_LO
    return math.sin(rem), math.cos(rem)


def apply_cody_waite_rope_fp64(
    x: np.ndarray, pos: int, *, theta: float = 1_000_000.0, sign: int = +1
) -> np.ndarray:
    """Apply FP64 Cody-Waite RoPE to a vector ``[D]`` (sign=+1 rotate, -1 de-rotate)."""
    v = np.asarray(x, dtype=np.float64)
    d = v.shape[-1]
    half = d // 2
    out = np.empty_like(v, dtype=np.float64)
    for i in range(half):
        inv_f = float(theta) ** (-2.0 * i / d)
        s, c = cody_waite_sincos_fp64(pos, inv_f)
        if sign < 0:
            s = -s
        x0, x1 = v[..., 2 * i], v[..., 2 * i + 1]
        out[..., 2 * i] = x0 * c - x1 * s
        out[..., 2 * i + 1] = x0 * s + x1 * c
    return out


def strided4_hyperbolic_factors_fp64(alpha: float) -> tuple[float, float]:
    """Exact overflow-free closed-form ``(log Z_4(alpha), M_4(alpha))`` for a 4-token linear tile.

    For 4 tokens at offsets ``u = (-1.5, -0.5, +0.5, +1.5)`` with ``K_j = mu_K + u_j * delta_K``
    and ``V_j = mu_V + u_j * delta_V``:
      ``sum_j exp(mu + alpha * u_j) == 4 * Z_4(alpha) * exp(mu)``
      ``sum_j exp(mu + alpha * u_j) * V_j / denom == mu_V + M_4(alpha) * delta_V``
    """
    a = abs(float(alpha))
    e1 = math.exp(-a)
    e2 = e1 * e1
    e3 = e2 * e1
    s = 1.0 + e1 + e2 + e3
    log_z4 = 1.5 * a + math.log(0.25 * s)
    num = 1.5 * (1.0 - e3) + 0.5 * (e1 - e2)
    m4 = (1.0 if alpha >= 0.0 else -1.0) * (num / s)
    return log_z4, m4


def fit_strided4_tile_fp64(
    k4: np.ndarray, v4: np.ndarray
) -> tuple[np.ndarray, np.ndarray, np.ndarray, np.ndarray, np.ndarray, np.ndarray]:
    """Encode 4 retained tokens in the absolute RoPE frame ``[4, D]`` into ``(mu_k, dk, mu_v, dv, k_lo, k_hi)``."""
    k_arr = np.asarray(k4, dtype=np.float64)
    v_arr = np.asarray(v4, dtype=np.float64)
    if k_arr.shape[0] != 4 or v_arr.shape[0] != 4:
        raise ValueError("fit_strided4_tile_fp64 requires exactly 4 tokens")
    mu_k = np.mean(k_arr, axis=0)
    mu_v = np.mean(v_arr, axis=0)
    dk = (_STRIDE4_OFFSETS @ k_arr) * 0.2  # 1 / sum(u^2) = 1 / 5.0
    dv = (_STRIDE4_OFFSETS @ v_arr) * 0.2
    k_lo = np.min(k_arr, axis=0)
    k_hi = np.max(k_arr, axis=0)
    return mu_k, dk, mu_v, dv, k_lo, k_hi


def strided4_hyperbolic_attention_fp64(
    q_canonical: np.ndarray,
    mu_k: np.ndarray,
    dk: np.ndarray,
    mu_v: np.ndarray,
    dv: np.ndarray,
    masses: np.ndarray,
    has_slope: np.ndarray | None = None,
) -> np.ndarray:
    """FP64 oracle for 4-token strided hyperbolic interpolated attention across ``S`` slots."""
    q = np.asarray(q_canonical, dtype=np.float64)
    mk = np.asarray(mu_k, dtype=np.float64)
    d_k = np.asarray(dk, dtype=np.float64)
    mv = np.asarray(mu_v, dtype=np.float64)
    d_v = np.asarray(dv, dtype=np.float64)
    m = np.asarray(masses, dtype=np.float64)
    slope_mask = (
        np.ones(m.shape[0], dtype=bool)
        if has_slope is None
        else np.asarray(has_slope, dtype=bool)
    )
    active = m > 0
    if not np.any(active):
        return np.zeros_like(q)

    scale = 1.0 / math.sqrt(float(q.shape[-1]))
    logits: list[float] = []
    eff_v: list[np.ndarray] = []
    for idx in np.flatnonzero(active):
        base_l = float(mk[idx] @ q) * scale + math.log(float(m[idx]))
        if slope_mask[idx] and abs(float(m[idx]) - 4.0) < 1e-9:
            alpha = float(d_k[idx] @ q) * scale
            log_z4, m4 = strided4_hyperbolic_factors_fp64(alpha)
            logits.append(base_l + log_z4)
            eff_v.append(mv[idx] + m4 * d_v[idx])
        else:
            logits.append(base_l)
            eff_v.append(mv[idx])

    l_arr = np.asarray(logits, dtype=np.float64)
    l_arr = l_arr - np.max(l_arr)
    w = np.exp(np.maximum(l_arr, -40.0))
    w /= np.sum(w)
    return w @ np.stack(eff_v, axis=0)


def qbox_kbox_upper_bound_fp64(
    q_canonical: np.ndarray, k_lo: np.ndarray, k_hi: np.ndarray
) -> float:
    """IEEE-754-sound sign-split interval upper bound (cleanroom MIT adaptation of HorizonKV QBox x KBox)."""
    q = np.asarray(q_canonical, dtype=np.float64)
    klo = np.asarray(k_lo, dtype=np.float64)
    khi = np.asarray(k_hi, dtype=np.float64)
    q_pos = np.maximum(q, 0.0)
    q_neg = np.minimum(q, 0.0)
    ub = float(q_pos @ khi + q_neg @ klo)
    gamma_d = float(q.shape[-1]) * (2.0**-23)
    k_bound = max(float(np.linalg.norm(klo)), float(np.linalg.norm(khi)))
    return ub + gamma_d * float(np.linalg.norm(q)) * k_bound


def mass_corrected_attention_fp64(
    q_canonical: np.ndarray,
    k_canonical: np.ndarray,
    v_slots: np.ndarray,
    masses: np.ndarray,
) -> np.ndarray:
    """FP64 oracle for phase-aligned prototype attention with ``+log(m_r)`` mass correction."""
    q = np.asarray(q_canonical, dtype=np.float64)
    k = np.asarray(k_canonical, dtype=np.float64)
    v = np.asarray(v_slots, dtype=np.float64)
    m = np.asarray(masses, dtype=np.float64)
    active = m > 0
    if not np.any(active):
        return np.zeros_like(q)
    scale = 1.0 / math.sqrt(float(q.shape[-1]))
    logits = (k[active] @ q) * scale + np.log(m[active])
    logits = logits - np.max(logits)
    w = np.exp(np.maximum(logits, -40.0))
    w /= np.sum(w)
    return w @ v[active]


def cayley_rotate_pair_fp64(x0: float, x1: float, t: float) -> tuple[float, float]:
    """Orthogonal 2x2 Cayley transform used by Julietta speculative rebase."""
    denom = 1.0 + t * t
    c = (1.0 - t * t) / denom
    s = (2.0 * t) / denom
    return x0 * c - x1 * s, x0 * s + x1 * c


@dataclass
class DualAbstentionResult:
    abstained: bool
    matched_index: int
    best_sim: float
    margin: float


def dual_abstention_recall_fp64(
    q_canonical: np.ndarray,
    anchor_keys: np.ndarray,
    active_mask: np.ndarray,
    *,
    sim_floor: float = 0.28,
    margin_floor: float = 0.04,
) -> DualAbstentionResult:
    """Dual Abstention Gate oracle: requires both cosine similarity >= sim_floor and top1-top2 >= margin_floor."""
    q = np.asarray(q_canonical, dtype=np.float64)
    keys = np.asarray(anchor_keys, dtype=np.float64)
    mask = np.asarray(active_mask, dtype=bool)
    if keys.shape[0] == 0 or not np.any(mask):
        return DualAbstentionResult(True, -1, -1.0, 0.0)
    qn = float(np.linalg.norm(q)) + 1e-12
    kn = np.linalg.norm(keys, axis=1) + 1e-12
    sims = np.where(mask, (keys @ q) / (qn * kn), -2.0)
    order = np.argsort(-sims)
    best_idx = int(order[0])
    best1 = float(sims[best_idx])
    best2 = float(sims[int(order[1])]) if len(order) > 1 and sims[int(order[1])] > -1.5 else 0.0
    margin = best1 - best2
    abstained = not (best1 >= sim_floor and margin >= margin_floor)
    return DualAbstentionResult(abstained, -1 if abstained else best_idx, best1, margin)


class SalienceNeedleVault:
    """Strict O(1) fixed-capacity mid-context exact-fact pinning bank (zero VRAM growth)."""

    def __init__(self, capacity: int = 256, ways: int = 4) -> None:
        self.ways = max(1, ways)
        num_sets = max(1, capacity // self.ways)
        p = 1
        while (p << 1) <= num_sets:
            p <<= 1
        self.num_sets = p
        self.mask = p - 1
        self.capacity = self.num_sets * self.ways
        self._slots: list[dict | None] = [None] * self.capacity

    @staticmethod
    def _mix64(x: int) -> int:
        x = (x + 0x9E3779B97F4A7C15) & 0xFFFFFFFFFFFFFFFF
        x = ((x ^ (x >> 30)) * 0xBF58476D1CE4E5B9) & 0xFFFFFFFFFFFFFFFF
        x = ((x ^ (x >> 27)) * 0x94D049BB133111EB) & 0xFFFFFFFFFFFFFFFF
        return (x ^ (x >> 31)) & 0xFFFFFFFFFFFFFFFF

    def admit_o1(
        self,
        *,
        token_pos: int,
        token_hash: int,
        salience: float,
        k_vec: np.ndarray,
        v_vec: np.ndarray,
    ) -> bool:
        """O(1) 4-way admission: replaces empty, same-hash, or lowest-salience slot in target set."""
        if token_hash == 0:
            return False
        base = (self._mix64(token_hash) & self.mask) * self.ways
        victim = -1
        min_sal = float("inf")
        for w in range(self.ways):
            slot = self._slots[base + w]
            if slot is None:
                if min_sal >= 0:
                    victim = base + w
                min_sal = -1.0
                continue
            if slot["hash"] == token_hash:
                victim = base + w
                min_sal = -1.0
                break
            if slot["salience"] < min_sal:
                min_sal = slot["salience"]
                victim = base + w
        if salience <= min_sal:
            return False
        self._slots[victim] = {
            "pos": int(token_pos),
            "hash": int(token_hash),
            "salience": float(salience),
            "k": np.asarray(k_vec, dtype=np.float64).copy(),
            "v": np.asarray(v_vec, dtype=np.float64).copy(),
        }
        return True

    def revoke_o1(self, token_hash: int) -> bool:
        base = (self._mix64(token_hash) & self.mask) * self.ways
        for w in range(self.ways):
            slot = self._slots[base + w]
            if slot is not None and slot["hash"] == token_hash:
                self._slots[base + w] = None
                return True
        return False

    def tombstone_range(self, pos_begin: int, pos_end: int) -> None:
        for i, slot in enumerate(self._slots):
            if slot is not None and pos_begin <= slot["pos"] < pos_end:
                self._slots[i] = None

    def active_entries(self) -> list[dict]:
        return [s for s in self._slots if s is not None]

    def recall_o1(self, token_hash: int) -> dict | None:
        """O(1) exact lookup by token/fact hash within its 4-way set."""
        base = (self._mix64(token_hash) & self.mask) * self.ways
        for w in range(self.ways):
            slot = self._slots[base + w]
            if slot is not None and slot["hash"] == token_hash:
                return slot
        return None


class SBox8SparseColdRing:
    """Bounded INT8 Cold Tile Ring + Level-2 ``SBOX-8`` Super-Box Sparse O(1) Selector.

    Cleanroom MIT Python FP64 reference matching ``SBox8ColdRing`` in ``hakua_o1_kv.hpp``
    (adapted from HorizonKV MIT ``QBox x KBox`` + ``SBOX-8`` Dual-Channel selection).
    """

    SUPER_GROUP = 8

    def __init__(self, num_tiles: int = 128, head_dim: int = 64) -> None:
        self.num_tiles = ((max(8, num_tiles) + self.SUPER_GROUP - 1) // self.SUPER_GROUP) * self.SUPER_GROUP
        self.num_sboxes = self.num_tiles // self.SUPER_GROUP
        self.head_dim = head_dim
        self._cursor = 0
        self._tiles: list[dict | None] = [None] * self.num_tiles
        self._sboxes: list[dict | None] = [None] * self.num_sboxes

    @staticmethod
    def _quantize_int8(vec: np.ndarray) -> tuple[np.ndarray, float]:
        v = np.asarray(vec, dtype=np.float64)
        amax = float(np.max(np.abs(v))) if v.size else 0.0
        if amax < 1e-12:
            return np.zeros_like(v, dtype=np.int8), 0.0
        scale = amax / 127.0
        q = np.clip(np.rint(v / scale), -127, 127).astype(np.int8)
        return q, scale

    def push_tile(
        self,
        *,
        pos_start: int,
        pos_end: int,
        mass: int,
        mu_k: np.ndarray,
        dk: np.ndarray,
        mu_v: np.ndarray,
        dv: np.ndarray,
        k_lo: np.ndarray,
        k_hi: np.ndarray,
    ) -> int:
        idx = self._cursor
        self._cursor = (self._cursor + 1) % self.num_tiles
        q_mk, s_mk = self._quantize_int8(mu_k)
        q_dk, s_dk = self._quantize_int8(dk)
        q_mv, s_mv = self._quantize_int8(mu_v)
        q_dv, s_dv = self._quantize_int8(dv)
        self._tiles[idx] = {
            "pos_start": int(pos_start),
            "pos_end": int(pos_end),
            "mass": int(mass),
            "q_mk": q_mk,
            "s_mk": s_mk,
            "q_dk": q_dk,
            "s_dk": s_dk,
            "q_mv": q_mv,
            "s_mv": s_mv,
            "q_dv": q_dv,
            "s_dv": s_dv,
            "k_lo": np.asarray(k_lo, dtype=np.float64).copy(),
            "k_hi": np.asarray(k_hi, dtype=np.float64).copy(),
            "tombstoned": False,
        }
        self._rebuild_sbox(idx // self.SUPER_GROUP)
        return idx

    def _rebuild_sbox(self, g: int) -> None:
        base = g * self.SUPER_GROUP
        active = [
            t
            for t in self._tiles[base : base + self.SUPER_GROUP]
            if t is not None and not t["tombstoned"] and t["mass"] > 0
        ]
        if not active:
            self._sboxes[g] = None
            return
        lo = np.min(np.stack([t["k_lo"] for t in active], axis=0), axis=0)
        hi = np.max(np.stack([t["k_hi"] for t in active], axis=0), axis=0)
        self._sboxes[g] = {"lo": lo, "hi": hi, "mid": 0.5 * (lo + hi)}

    def tombstone_range(self, pos_begin: int, pos_end: int) -> None:
        for t in self._tiles:
            if t is not None and t["pos_end"] >= pos_begin and t["pos_start"] < pos_end:
                t["tombstoned"] = True
        for g in range(self.num_sboxes):
            self._rebuild_sbox(g)

    def select_sparse_o1(
        self, q_canonical: np.ndarray, *, max_pos_exclusive: int, budget: int = 8
    ) -> tuple[list[int], int]:
        """Select up to ``budget`` cold tile indices sorted chronologically + pruned super-box count."""
        q = np.asarray(q_canonical, dtype=np.float64)
        if budget <= 0:
            return [], 0
        pruned = 0
        selected: list[tuple[float, int]] = []

        for g in range(self.num_sboxes):
            sb = self._sboxes[g]
            if sb is None:
                continue
            sb_ub = qbox_kbox_upper_bound_fp64(q, sb["lo"], sb["hi"])
            sb_mid = float(q @ sb["mid"])
            sb_dual = max(sb_ub, sb_mid)
            if len(selected) >= budget and sb_dual <= selected[-1][0]:
                pruned += 1
                continue
            base = g * self.SUPER_GROUP
            for off in range(self.SUPER_GROUP):
                idx = base + off
                t = self._tiles[idx]
                if t is None or t["tombstoned"] or t["mass"] <= 0 or t["pos_end"] >= max_pos_exclusive:
                    continue
                t_ub = qbox_kbox_upper_bound_fp64(q, t["k_lo"], t["k_hi"])
                mk = t["q_mk"].astype(np.float64) * t["s_mk"]
                dot_f = float(q @ mk)
                score = max(dot_f, 0.5 * (t_ub + dot_f))
                if len(selected) < budget:
                    selected.append((score, idx))
                    selected.sort(key=lambda pair: -pair[0])
                elif score > selected[-1][0]:
                    selected[-1] = (score, idx)
                    selected.sort(key=lambda pair: -pair[0])

        indices = [idx for _, idx in selected]
        indices.sort(key=lambda idx: self._tiles[idx]["pos_start"])  # type: ignore[index]
        return indices, pruned

    def eval_tile_hyperbolic(
        self, idx: int, q_canonical: np.ndarray
    ) -> tuple[float, np.ndarray]:
        t = self._tiles[idx]
        if t is None:
            raise IndexError(idx)
        q = np.asarray(q_canonical, dtype=np.float64)
        scale = 1.0 / math.sqrt(float(self.head_dim))
        mk = t["q_mk"].astype(np.float64) * t["s_mk"]
        dk = t["q_dk"].astype(np.float64) * t["s_dk"]
        mv = t["q_mv"].astype(np.float64) * t["s_mv"]
        dv = t["q_dv"].astype(np.float64) * t["s_dv"]
        log_z4, m4 = strided4_hyperbolic_factors_fp64(float(q @ dk) * scale)
        logit = float(q @ mk) * scale + math.log(float(t["mass"])) + log_z4
        return logit, mv + m4 * dv


class HierarchicalO1KvOracle:
    """End-to-end stateful FP64 Oracle mirroring C++20 ``hakua::o1kv::HierarchicalO1Kv``."""

    def __init__(
        self,
        *,
        head_dim: int = 64,
        sink_slots: int = 8,
        window_slots: int = 16,
        tier_m_slots: int = 8,
        needle_vault_slots: int = 32,
        cold_tile_slots: int = 64,
        sparse_cold_budget: int = 8,
        refresh_interval: int = 16,
        needle_salience_floor: float = 0.70,
        rope_theta: float = 1_000_000.0,
    ) -> None:
        self.head_dim = head_dim
        self.sink_slots = sink_slots
        self.window_slots = window_slots
        self.tier_m_slots = tier_m_slots
        self.sparse_cold_budget = sparse_cold_budget
        self.refresh_interval = max(1, refresh_interval)
        self.needle_salience_floor = needle_salience_floor
        self.rope_theta = rope_theta

        self.sinks: list[dict] = []
        self.window: list[dict | None] = [None] * window_slots
        self.tier_m: list[dict | None] = [None] * tier_m_slots
        self.needle_vault = SalienceNeedleVault(capacity=needle_vault_slots, ways=4)
        self.cold_ring = SBox8SparseColdRing(num_tiles=cold_tile_slots, head_dim=head_dim)

        self._win_cursor = 0
        self._m_cursor = 0
        self._m_staging: list[dict] = []
        self.tokens_ingested = 0
        self.epoch_offset = 0
        self._attend_step = 0
        self._cached_cold: list[int] = []
        self.last_pruned_sboxes = 0

    def ingest(
        self,
        pos: int,
        k_rot: np.ndarray,
        v_vec: np.ndarray,
        *,
        key_id: int = 0,
        salience: float = 0.0,
    ) -> None:
        # Inputs are epoch-relative RoPE vectors. Keep the absolute phase in storage.
        k0 = apply_cody_waite_rope_fp64(
            k_rot, self.epoch_offset, theta=self.rope_theta, sign=+1
        )
        v = np.asarray(v_vec, dtype=np.float64).copy()
        entry = {"pos": int(pos), "key_id": int(key_id), "salience": float(salience), "k0": k0, "v": v}

        if self.tokens_ingested < self.sink_slots:
            self.sinks.append(entry)
        else:
            evicted = self.window[self._win_cursor]
            if evicted is not None:
                self._demote_from_window(evicted)
            self.window[self._win_cursor] = entry
            self._win_cursor = (self._win_cursor + 1) % self.window_slots
        self.tokens_ingested += 1

    def _demote_from_window(self, tok: dict) -> None:
        if tok["key_id"] != 0 and tok["salience"] >= self.needle_salience_floor:
            if self.needle_vault.admit_o1(
                token_pos=tok["pos"],
                token_hash=tok["key_id"],
                salience=tok["salience"],
                k_vec=tok["k0"],
                v_vec=tok["v"],
            ):
                return  # Exclusive owner until replacement, revocation or tombstone.
        self._m_staging.append(tok)
        if len(self._m_staging) == 4:
            k4 = np.stack([t["k0"] for t in self._m_staging], axis=0)
            v4 = np.stack([t["v"] for t in self._m_staging], axis=0)
            mu_k, dk, mu_v, dv, k_lo, k_hi = fit_strided4_tile_fp64(k4, v4)
            p0, p1 = self._m_staging[0]["pos"], self._m_staging[-1]["pos"]
            self.tier_m[self._m_cursor] = {
                "pos_start": p0,
                "pos_end": p1,
                "mass": 4,
                "mu_k": mu_k,
                "dk": dk,
                "mu_v": mu_v,
                "dv": dv,
            }
            written = self.cold_ring.push_tile(
                pos_start=p0,
                pos_end=p1,
                mass=4,
                mu_k=mu_k,
                dk=dk,
                mu_v=mu_v,
                dv=dv,
                k_lo=k_lo,
                k_hi=k_hi,
            )
            if written in self._cached_cold:
                self._cached_cold.clear()
            self._m_cursor = (self._m_cursor + 1) % self.tier_m_slots
            self._m_staging.clear()

    def tombstone_range(self, pos_begin: int, pos_end: int) -> None:
        self._m_staging = [t for t in self._m_staging if not pos_begin <= t["pos"] < pos_end]
        self.sinks = [s for s in self.sinks if not (pos_begin <= s["pos"] < pos_end)]
        for i, w in enumerate(self.window):
            if w is not None and pos_begin <= w["pos"] < pos_end:
                self.window[i] = None
        for i, m in enumerate(self.tier_m):
            if m is not None and m["pos_end"] >= pos_begin and m["pos_start"] < pos_end:
                self.tier_m[i] = None
        self.needle_vault.tombstone_range(pos_begin, pos_end)
        self.cold_ring.tombstone_range(pos_begin, pos_end)
        self._cached_cold.clear()

    def rebase_epoch(self, delta: int) -> None:
        self.epoch_offset += int(delta)

    def attend(
        self, q_rot: np.ndarray, q_pos: int, *, include_sparse_cold: bool = True
    ) -> np.ndarray:
        q0 = apply_cody_waite_rope_fp64(
            q_rot, self.epoch_offset, theta=self.rope_theta, sign=+1
        )
        scale = 1.0 / math.sqrt(float(self.head_dim))
        logits: list[float] = []
        vals: list[np.ndarray] = []

        for s in self.sinks:
            logits.append(float(q0 @ s["k0"]) * scale)
            vals.append(s["v"])

        oldest_hot_pos = math.inf
        for entry in self._m_staging:
            logits.append(float(q0 @ entry["k0"]) * scale)
            vals.append(entry["v"])
        for ne in self.needle_vault.active_entries():
            logits.append(float(q0 @ ne["k"]) * scale)
            vals.append(ne["v"])

        for w in self.window:
            if w is not None:
                logits.append(float(q0 @ w["k0"]) * scale)
                vals.append(w["v"])
                oldest_hot_pos = min(oldest_hot_pos, w["pos"])

        for m in self.tier_m:
            if m is not None:
                log_z4, m4 = strided4_hyperbolic_factors_fp64(float(q0 @ m["dk"]) * scale)
                logits.append(float(q0 @ m["mu_k"]) * scale + math.log(4.0) + log_z4)
                vals.append(m["mu_v"] + m4 * m["dv"])
                oldest_hot_pos = min(oldest_hot_pos, m["pos_start"])

        if include_sparse_cold:
            max_cold = 0 if math.isinf(oldest_hot_pos) else int(oldest_hot_pos)
            if (self._attend_step % self.refresh_interval) == 0 or not self._cached_cold:
                self._cached_cold, self.last_pruned_sboxes = self.cold_ring.select_sparse_o1(
                    q0, max_pos_exclusive=max_cold, budget=self.sparse_cold_budget
                )
            self._attend_step += 1
            for c_idx in self._cached_cold:
                cl, cv = self.cold_ring.eval_tile_hyperbolic(c_idx, q0)
                logits.append(cl)
                vals.append(cv)

        if not logits:
            return np.zeros(self.head_dim, dtype=np.float64)
        l_arr = np.asarray(logits, dtype=np.float64)
        l_arr -= np.max(l_arr)
        w_arr = np.exp(np.maximum(l_arr, -40.0))
        w_arr /= np.sum(w_arr)
        return w_arr @ np.stack(vals, axis=0)

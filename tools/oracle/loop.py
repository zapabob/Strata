"""Looped Transformer Oracle (``glm-loop`` & ``inkling2``).

Cleanroom FP64 reference covering both recurrent-depth loop architectures in Hakua/Strata:
1. ``glm-loop`` (GLM-5.4):
   - Pre-loop layers -> Loop region executed for ``R`` cycles with step-specific residual
     gates ``g_r = sigmoid(gate_logits_r)`` and optional step embeddings -> Post-loop layers.
2. ``inkling2`` (Inkling-2-Mini):
   - Looped MoE with per-step **loop-entropy early-exit guard** (``shannon_entropy``):
     computes output distribution entropy after each loop step and exits early once
     entropy <= ``entropy_threshold`` (confident prediction) or max cycles reached.
"""
from __future__ import annotations

from dataclasses import dataclass
from typing import Callable

import numpy as np

from .parity import stable_softmax


def sigmoid(x: np.ndarray | float) -> np.ndarray:
    arr = np.asarray(x, dtype=np.float64)
    return 1.0 / (1.0 + np.exp(-arr))


def shannon_entropy(logits: np.ndarray, *, eps: float = 1e-12) -> float:
    """Shannon entropy H(p) = -sum p log p in nats (float64)."""
    p = np.clip(stable_softmax(logits, axis=-1), eps, 1.0)
    p = p / np.sum(p, axis=-1, keepdims=True)
    return float(-np.sum(p * np.log(p), axis=-1).mean())


@dataclass(frozen=True)
class LoopTrace:
    output: np.ndarray
    steps_executed: int
    stopped_early: bool
    step_entropies: list[float]


def glm_loop_forward(
    x: np.ndarray,
    *,
    pre_fn: Callable[[np.ndarray], np.ndarray],
    loop_fn: Callable[[np.ndarray, int], np.ndarray],
    post_fn: Callable[[np.ndarray], np.ndarray],
    num_cycles: int = 2,
    cycle_gate_logits: np.ndarray | None = None,
) -> LoopTrace:
    """Golden reference for ``glm-loop`` (pre-loop -> R gated cycles -> post-loop)."""
    h = np.asarray(pre_fn(np.asarray(x, dtype=np.float64)), dtype=np.float64)
    h_entry = h.copy()
    for cycle in range(num_cycles):
        delta = np.asarray(loop_fn(h, cycle), dtype=np.float64)
        if cycle_gate_logits is not None:
            g = sigmoid(cycle_gate_logits[cycle])
            h = g * delta + (1.0 - g) * h_entry
        else:
            h = h + delta
    out = np.asarray(post_fn(h), dtype=np.float64)
    return LoopTrace(output=out, steps_executed=num_cycles, stopped_early=False, step_entropies=[])


def inkling_loop_entropy_forward(
    x: np.ndarray,
    *,
    loop_step_fn: Callable[[np.ndarray, int], np.ndarray],
    lm_head: np.ndarray,
    max_steps: int = 4,
    min_steps: int = 1,
    entropy_threshold: float = 0.25,
) -> LoopTrace:
    """Golden reference for ``inkling2`` looped MoE with entropy early-exit guard."""
    h = np.asarray(x, dtype=np.float64)
    head = np.asarray(lm_head, dtype=np.float64)
    entropies: list[float] = []
    stopped_early = False

    for step in range(max_steps):
        h = np.asarray(loop_step_fn(h, step), dtype=np.float64)
        logits = h @ head.T
        ent = shannon_entropy(logits)
        entropies.append(ent)
        if (step + 1) >= min_steps and ent <= entropy_threshold and (step + 1) < max_steps:
            stopped_early = True
            return LoopTrace(
                output=h,
                steps_executed=step + 1,
                stopped_early=stopped_early,
                step_entropies=entropies,
            )

    return LoopTrace(
        output=h,
        steps_executed=max_steps,
        stopped_early=stopped_early,
        step_entropies=entropies,
    )

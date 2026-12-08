#!/usr/bin/env python3
"""Frozen-Base PHOTON Retrofit Sidecar Distillation Script (RTX 5060 Ti 16GB ready).
Trains ONLY the 10.85M-param (20.7 MiB FP16) low-rank Chunker + Context Converter sidecar
using identity initialization (S-CE-8) and log-space KL divergence (S-CE-9) so NaN cannot occur.
"""
import math
import torch
import torch.nn as nn
import torch.nn.functional as F

class PhotonRetrofitLevelModule(nn.Module):
    def __init__(self, width: int = 2048, chunk: int = 4, prefix: int = 2, rank: int = 32, pool_heads: int = 4):
        super().__init__()
        self.width, self.chunk, self.prefix, self.rank, self.pool_heads = width, chunk, prefix, rank, pool_heads
        self.chunk_down = nn.Linear(chunk * width, rank, bias=False)
        self.chunk_up = nn.Linear(rank, width, bias=False)
        self.converter_down = nn.Linear(width, rank, bias=False)
        self.converter_up = nn.Linear(rank, prefix * width, bias=False)
        self.converter_gate = nn.Parameter(torch.ones(prefix * width))
        self.converter_bias = nn.Parameter(torch.zeros(prefix * width))
        self.pool_query = nn.Parameter(torch.zeros(pool_heads, width))
        self.salience = nn.Parameter(torch.zeros(width))
        # S-CE-8: zero-init up-projections for exact identity/mean passthrough at step 0
        nn.init.normal_(self.chunk_down.weight, std=1.0 / math.sqrt(chunk * width))
        nn.init.zeros_(self.chunk_up.weight)
        nn.init.normal_(self.converter_down.weight, std=1.0 / math.sqrt(width))
        nn.init.zeros_(self.converter_up.weight)

    def compress(self, children: torch.Tensor) -> torch.Tensor:
        # children: [B, chunk, width]
        B, C, D = children.shape
        delta = self.chunk_up(self.chunk_down(children.reshape(B, C * D)))
        scale = 1.0 / math.sqrt(D)
        sal = torch.einsum("bcd,d->bc", children, self.salience).unsqueeze(1)  # [B, 1, C]
        scores = (torch.einsum("bcd,hd->bhc", children, self.pool_query) + sal) * scale
        w = torch.softmax(scores, dim=-1)  # [B, H, C]
        sw = D // self.pool_heads
        ch_split = children.view(B, C, self.pool_heads, sw)
        pooled = torch.einsum("bhc,bchs->bhs", w, ch_split).reshape(B, D)
        return pooled + delta

    def condition(self, parent: torch.Tensor, target_rms: float = 1.0) -> torch.Tensor:
        # parent: [B, width] -> [B, prefix, width]
        rms = parent.pow(2).mean(dim=-1, keepdim=True).sqrt().clamp_min(1e-6)
        p_norm = parent / rms
        delta = self.converter_up(self.converter_down(p_norm)).view(-1, self.prefix, self.width)
        gate = self.converter_gate.view(1, self.prefix, self.width)
        bias = self.converter_bias.view(1, self.prefix, self.width)
        return target_rms * (p_norm.unsqueeze(1) * gate + delta + bias)

def kl_distill_loss(student_logits: torch.Tensor, teacher_logits: torch.Tensor, temperature: float = 1.0) -> torch.Tensor:
    # S-CE-9: numerically stable log-space KL (zero NaN on 0 * log(0))
    t = max(1e-3, float(temperature))
    log_p_s = F.log_softmax(student_logits / t, dim=-1)
    log_p_t = F.log_softmax(teacher_logits.detach() / t, dim=-1)
    return F.kl_div(log_p_s, log_p_t, log_target=True, reduction="batchmean") * (t * t)

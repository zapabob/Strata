"""CLI entrypoint for the Hakua / Strata Cleanroom Oracle Reference Suite.

Usage:
  python -m tools.oracle list [--source upstream|hakua-custom] [--feature NAME] [--json]
  python -m tools.oracle show <model_id_or_family> [--json]
  python -m tools.oracle inspect-hf <config.json>
  python -m tools.oracle inspect-gguf <model.gguf>
  python -m tools.oracle selftest [--json]
"""
from __future__ import annotations

import argparse
import json
import sys
from typing import Any

import numpy as np

from .catalog import inspect_gguf_header, inspect_hf_config, list_catalog, lookup_model
from .chips import chips_dynamic_quant_plan, orthogonalize_weight_direction, parse_hf_gguf_filename
from .cross_quant import (
    assert_same_tokenizer,
    compare_cross_quant_logits,
    diff_gguf_quant_maps,
    inspect_gguf_for_cross_quant,
    tokenizer_fingerprint_from_hf,
    tokenizer_fingerprint_from_vocab,
)
from .dflash2 import dflash2_context_project, selector_codebook_gather, verify_draft_block_greedy, verify_draft_block_stochastic
from .dsa import dsa_sparse_mla_forward, mla_absorbed_scores, mla_unabsorbed_scores
from .engines_extra import (
    gdn_step_ref,
    mamba2_step_ref,
    mhc_mix_ref,
    pq2_dequantize,
    pq2_quantize,
    sigmoid_moe_ref,
    spin8_kv_dequantize,
    spin8_kv_quantize,
    universal_block_forward,
)
from .flash_attention4 import apply_rope, attention_exact_fp64, flash_attention4_forward
from .hierarchical_o1_kv_ref import (
    apply_cody_waite_rope_fp64,
    cayley_rotate_pair_fp64,
    dual_abstention_recall_fp64,
    mass_corrected_attention_fp64,
)
from .gsq_rco import (
    dequantize_gsq,
    gsq_rco_tensor_plan,
    gsq_rco_vec_dot,
    gsq_rco_vec_dot_fused,
    hadamard_matrix,
    quantize_gsq,
    rco_rotate_2d,
    rco_unrotate_2d,
)
from .loop import glm_loop_forward, inkling_loop_entropy_forward
from .mtp import MtpLayerWeights, mtp_draft_chain_greedy, verify_mtp_chain
from .parity import evaluate_parity_gate
from .qsa import qsa_attention_ref, top_k_indices


def run_selftest() -> dict[str, Any]:
    """Run deterministic end-to-end verification of every oracle module."""
    rng = np.random.default_rng(20261225)
    results: dict[str, Any] = {}

    # 1. GSQ-RCO / GSORSQ
    h32 = hadamard_matrix(32)
    ortho_err = float(np.max(np.abs(h32.T @ h32 - np.eye(32))))
    w = rng.standard_normal((64, 64))
    w_rt = rco_unrotate_2d(rco_rotate_2d(w, 32, 32), 32, 32)
    rco_2d_err = float(np.max(np.abs(w - w_rt)))
    qb4 = quantize_gsq(w, "GSQ4_XS", group_size=32, rco_block=32)
    x = rng.standard_normal(64)
    dot_std = gsq_rco_vec_dot(qb4, x)
    dot_fused = gsq_rco_vec_dot_fused(qb4, x)
    fused_err = float(np.max(np.abs(dot_std - dot_fused)))
    results["gsq_rco"] = {
        "ok": ortho_err < 1e-12 and rco_2d_err < 1e-12 and fused_err < 1e-12,
        "hadamard_ortho_err": ortho_err,
        "rco_2d_roundtrip_err": rco_2d_err,
        "fused_dot_err": fused_err,
    }

    # 2. DFlash-2
    feats = rng.standard_normal((8, 128))
    fc = rng.standard_normal((32, 128)) * 0.1
    hn = np.ones(32)
    ctx = dflash2_context_project(feats, fc, hn)
    cb = rng.standard_normal((16, 32))
    cb_bf16 = selector_codebook_gather(cb, np.array([0, 3, 7]), selq4=False)
    cb_q4 = selector_codebook_gather(cb, np.array([0, 3, 7]), selq4=True)
    t_logits = rng.standard_normal((5, 32))
    draft = [int(np.argmax(t_logits[i])) for i in range(4)]
    v_greedy = verify_draft_block_greedy(draft, t_logits)
    v_stoch = verify_draft_block_stochastic(draft, t_logits[:4], t_logits, rng)
    results["dflash2"] = {
        "ok": ctx.shape == (8, 32) and v_greedy.num_accepted == 4 and v_stoch.num_accepted == 4,
        "greedy_accept": v_greedy.num_accepted,
        "stochastic_accept": v_stoch.num_accepted,
        "selq4_max_err": float(np.max(np.abs(cb_bf16 - cb_q4))),
    }

    # 3. MTP
    h_dim, vocab = 32, 48
    emb = rng.standard_normal((vocab, h_dim)) * 0.2
    head = rng.standard_normal((vocab, h_dim)) * 0.2
    layers = [
        MtpLayerWeights(np.ones(h_dim), np.ones(h_dim), rng.standard_normal((h_dim, 2 * h_dim)) * 0.1, np.ones(h_dim))
        for _ in range(3)
    ]
    d_toks, d_logits = mtp_draft_chain_greedy(rng.standard_normal(h_dim), 5, emb, head, layers)
    mtp_target = np.vstack([d_logits, rng.standard_normal((1, vocab))])
    mtp_res = verify_mtp_chain(d_toks, mtp_target)
    results["mtp"] = {"ok": mtp_res.num_accepted == 3, "accepted": mtp_res.num_accepted}

    # 4. QSA
    scores = np.array([1.0, float("nan"), 2.0, 2.0, float("inf"), 0.5, 2.0])
    idx = top_k_indices(scores, 3, guard=True)
    q_vec = rng.standard_normal(16)
    k_mat = rng.standard_normal((40, 16))
    v_mat = rng.standard_normal((40, 16))
    qsa_out, qsa_sel = qsa_attention_ref(q_vec, k_mat, v_mat, budget=12, n_sink=2, n_tail=4)
    results["qsa"] = {
        "ok": idx == [2, 3, 6] and len(qsa_sel) == 12 and qsa_sel == sorted(qsa_sel),
        "tie_nan_indices": idx,
        "selected_count": len(qsa_sel),
    }

    # 5. DSA + Absorbed MLA
    h_q, d_nope, d_rope, r_kv, d_v, t_len = 4, 16, 8, 12, 16, 32
    qn = rng.standard_normal((h_q, d_nope))
    qr = rng.standard_normal((h_q, d_rope))
    ckv = rng.standard_normal((t_len, r_kv))
    kr = rng.standard_normal((t_len, d_rope))
    wuk = rng.standard_normal((h_q, d_nope, r_kv))
    wuv = rng.standard_normal((h_q, d_v, r_kv))
    s_unabs = mla_unabsorbed_scores(qn, qr, ckv, kr, wuk)
    s_abs = mla_absorbed_scores(qn, qr, ckv, kr, wuk)
    mla_equiv_err = float(np.max(np.abs(s_unabs - s_abs)))
    dsa_out, dsa_sel = dsa_sparse_mla_forward(
        qn, qr, ckv, kr, wuk, wuv,
        rng.standard_normal((4, 8)), rng.standard_normal((t_len, 8)), np.ones(4), topk=8,
    )
    results["dsa_mla"] = {
        "ok": mla_equiv_err < 1e-11 and dsa_out.shape == (h_q, d_v) and len(dsa_sel) == 8,
        "mla_absorbed_vs_unabsorbed_err": mla_equiv_err,
        "dsa_selected": len(dsa_sel),
    }

    # 6. Loop (glm-loop & inkling2)
    x0 = rng.standard_normal(16)
    g_trace = glm_loop_forward(
        x0, pre_fn=lambda v: v, loop_fn=lambda v, c: v * 0.5, post_fn=lambda v: v,
        num_cycles=2, cycle_gate_logits=np.array([0.0, 1.0]),
    )
    sharp_head = np.eye(16) * 20.0
    i_trace = inkling_loop_entropy_forward(
        np.eye(16)[0], loop_step_fn=lambda v, s: v, lm_head=sharp_head,
        max_steps=4, min_steps=1, entropy_threshold=0.1,
    )
    results["loop"] = {
        "ok": g_trace.steps_executed == 2 and i_trace.stopped_early and i_trace.steps_executed == 1,
        "glm_steps": g_trace.steps_executed,
        "inkling_early_exit_step": i_trace.steps_executed,
    }

    # 7. FlashAttention-4 (GQA + RoPE + causal + sliding window + softcap)
    q_fa = apply_rope(rng.standard_normal((24, 4, 16)), np.arange(24))
    k_fa = apply_rope(rng.standard_normal((24, 2, 16)), np.arange(24))
    v_fa = rng.standard_normal((24, 2, 16))
    ref_fa = attention_exact_fp64(q_fa, k_fa, v_fa, causal=True, sliding_window=12, softcap=30.0)
    tiled_fa = flash_attention4_forward(q_fa, k_fa, v_fa, block_q=7, block_kv=5, causal=True, sliding_window=12, softcap=30.0)
    fa_err = float(np.max(np.abs(ref_fa - tiled_fa)))
    results["flash_attention4"] = {"ok": fa_err < 1e-12, "max_abs_err": fa_err}

    # 8. CHiPS
    desc = parse_hf_gguf_filename("Muse-Glimmer-1.5-30B-CHiPS-Abliterated-UD-IQ4_XS.gguf")
    w_c = rng.standard_normal((32, 32))
    r_dir = rng.standard_normal(32)
    w_orth = orthogonalize_weight_direction(w_c, r_dir, axis=1)
    orth_res = float(np.linalg.norm(w_orth @ r_dir))
    c_plan = chips_dynamic_quant_plan(["blk.0.attn_q.weight", "blk.0.ffn_gate_exps.weight", "blk.0.ffn_gate_inp.weight"])
    results["chips"] = {
        "ok": desc.is_chips and desc.is_abliterated and desc.quant_tag == "UD-IQ4_XS" and orth_res < 1e-12,
        "abliteration_residual": orth_res,
        "plan_sample": c_plan,
    }

    # 9. All-engine extra primitives (GDN, Mamba-2, Spin8, mHC, Sigmoid-MoE, PQ2, Universal 4-layer block)
    s_gdn, y_gdn = gdn_step_ref(np.zeros((2, 8, 8)), rng.standard_normal((2, 8)), rng.standard_normal((2, 8)), rng.standard_normal((2, 8)), np.full(2, 0.9), np.full(2, 0.5))
    s_m2, y_m2 = mamba2_step_ref(np.zeros((2, 8, 4)), rng.standard_normal((2, 8)), np.full(2, 0.9), rng.standard_normal((2, 4)), rng.standard_normal((2, 4)), np.ones(2), np.full(2, 0.1))
    kv = rng.standard_normal((4, 32))
    q_s8, sc_s8 = spin8_kv_quantize(kv, block_size=32)
    kv_rec = spin8_kv_dequantize(q_s8, sc_s8, block_size=32)
    mhc_out = mhc_mix_ref(rng.standard_normal((4, 16)), rng.standard_normal((4, 4)), np.zeros(4), np.zeros(4), lambda v: v * 0.1)
    moe_out, moe_idx, _ = sigmoid_moe_ref(rng.standard_normal(16), rng.standard_normal((6, 16)), [lambda v: v for _ in range(6)], top_k=2, shared_expert_fn=lambda v: v * 0.5)
    cents = rng.standard_normal((4, 4, 4))
    pq_codes = pq2_quantize(rng.standard_normal((3, 16)), cents)
    pq_rec = pq2_dequantize(pq_codes, cents)
    blk = universal_block_forward(rng.standard_normal(16), pre_mixer_norm_w=np.ones(16), mixer_fn=lambda v: v * 0.2, ffn_norm_w=np.ones(16), ffn_fn=lambda v: v * 0.3, post_attn_norm_w=np.ones(16))
    gate = evaluate_parity_gate("fa4_self", ref_fa.reshape(-1, 16), tiled_fa.reshape(-1, 16))
    results["engines_extra"] = {
        "ok": (
            y_gdn.shape == (2, 8) and y_m2.shape == (2, 8)
            and float(np.max(np.abs(kv - kv_rec))) < 0.05
            and mhc_out.shape == (4, 16) and len(moe_idx) == 2
            and pq_rec.shape == (3, 16) and blk["output"].shape == (16,)
            and gate.passed
        ),
        "spin8_max_err": float(np.max(np.abs(kv - kv_rec))),
        "parity_gate_kld": gate.kld,
    }

    # 10. Strict Total-O(1) Hierarchical KV + FP64 Cody-Waite RoPE + log(m_r) Attn + Dual Abstention + Julietta Cayley
    x_cw = np.array([1.0, 0.0] * 16, dtype=np.float64)
    cw_phases = {round(float(apply_cody_waite_rope_fp64(x_cw, 500_000_000 + r, theta=1_000_000.0)[0]), 6) for r in range(32)}
    cw_rt = float(np.max(np.abs(apply_cody_waite_rope_fp64(apply_cody_waite_rope_fp64(x_cw, 500_000_000, sign=+1), 500_000_000, sign=-1) - x_cw)))
    q0_m, ka_m, va_m, kb_m, vb_m = rng.standard_normal(16), rng.standard_normal(16), rng.standard_normal(16), rng.standard_normal(16), rng.standard_normal(16)
    m_exp = mass_corrected_attention_fp64(q0_m, np.stack([ka_m] * 4 + [kb_m]), np.stack([va_m] * 4 + [vb_m]), np.ones(5))
    m_mrg = mass_corrected_attention_fp64(q0_m, np.stack([ka_m, kb_m]), np.stack([va_m, vb_m]), np.array([4.0, 1.0]))
    mass_err = float(np.max(np.abs(m_exp - m_mrg)))
    anc = np.eye(8, dtype=np.float64)[:3]
    rec_ok = not dual_abstention_recall_fp64(anc[1], anc, np.array([True, True, True])).abstained
    rec_rev = dual_abstention_recall_fp64(anc[1], anc, np.array([True, False, True])).abstained
    cx0, cx1 = 0.6, 0.8
    for _ in range(500):
        cx0, cx1 = cayley_rotate_pair_fp64(cx0, cx1, 0.13)
    cayley_err = abs((cx0 * cx0 + cx1 * cx1) ** 0.5 - 1.0)
    results["hierarchical_o1_kv"] = {
        "ok": len(cw_phases) == 32 and cw_rt < 1e-12 and mass_err < 1e-12 and rec_ok and rec_rev and cayley_err < 1e-12,
        "cody_waite_500m_unique_phases": len(cw_phases),
        "cody_waite_roundtrip_err": cw_rt,
        "log_mass_attn_err": mass_err,
        "julietta_cayley_norm_err": cayley_err,
    }

    all_ok = all(v["ok"] for v in results.values())
    return {"ok": all_ok, "modules": results}


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(prog="python -m tools.oracle", description="Hakua / Strata Cleanroom Oracle Reference Suite")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p_list = sub.add_parser("list", help="List upstream and Hakua custom catalog entries")
    p_list.add_argument("--source", choices=("upstream", "hakua-custom"))
    p_list.add_argument("--feature")
    p_list.add_argument("--json", action="store_true")

    p_show = sub.add_parser("show", help="Show full oracle contract for a model family")
    p_show.add_argument("model")
    p_show.add_argument("--json", action="store_true")

    p_hf = sub.add_parser("inspect-hf", help="Inspect a Hugging Face Hub config.json")
    p_hf.add_argument("config_path")

    p_gguf = sub.add_parser("inspect-gguf", help="Inspect a GGUF file header & quant distribution")
    p_gguf.add_argument("gguf_path")

    p_cq = sub.add_parser("compare-quant", help="Compare two GGUFs or tokenizer+logits dumps across mixed/different quant sizes")
    p_cq.add_argument("--ref", required=True, help="Reference GGUF or HF tokenizer.json")
    p_cq.add_argument("--cand", required=True, help="Candidate GGUF or HF tokenizer.json")
    p_cq.add_argument("--ref-logits", help="Optional reference logits (.npy)")
    p_cq.add_argument("--cand-logits", help="Optional candidate logits (.npy)")
    p_cq.add_argument("--cand-bpw", type=float, default=None, help="Override candidate effective BPW (when not using GGUF)")

    p_st = sub.add_parser("selftest", help="Run all oracle reference self-tests")
    p_st.add_argument("--json", action="store_true")

    args = ap.parse_args(argv)
    if args.cmd == "list":
        entries = list_catalog(source=args.source, feature=args.feature)
        if args.json:
            print(json.dumps([e.to_dict() for e in entries], indent=2))
        else:
            for e in entries:
                print(f"{e.id:28s} [{e.source:12s}] component={e.engine_component:17s} features={','.join(e.features)}")
        return 0
    if args.cmd == "show":
        entry = lookup_model(args.model)
        if entry is None:
            print(f"Model not found: {args.model}", file=sys.stderr)
            return 2
        print(json.dumps(entry.to_dict(), indent=2, ensure_ascii=False))
        return 0
    if args.cmd == "inspect-hf":
        print(json.dumps(inspect_hf_config(args.config_path), indent=2, ensure_ascii=False))
        return 0
    if args.cmd == "inspect-gguf":
        print(json.dumps(inspect_gguf_header(args.gguf_path), indent=2, ensure_ascii=False))
        return 0
    if args.cmd == "compare-quant":
        ref_p, cand_p = str(args.ref), str(args.cand)
        if ref_p.lower().endswith(".gguf") and cand_p.lower().endswith(".gguf"):
            ref_fp, ref_t, ref_bpw = inspect_gguf_for_cross_quant(ref_p)
            cand_fp, cand_t, cand_bpw = inspect_gguf_for_cross_quant(cand_p)
            qdiff = diff_gguf_quant_maps(ref_t, cand_t)
            same_q = qdiff["changed_qtype_tensors"] == 0 and not qdiff["only_in_ref"] and not qdiff["only_in_cand"]
        else:
            ref_fp = inspect_gguf_for_cross_quant(ref_p)[0] if ref_p.lower().endswith(".gguf") else tokenizer_fingerprint_from_hf(ref_p)
            cand_fp = inspect_gguf_for_cross_quant(cand_p)[0] if cand_p.lower().endswith(".gguf") else tokenizer_fingerprint_from_hf(cand_p)
            ref_bpw = 16.0
            cand_bpw = args.cand_bpw if args.cand_bpw is not None else 4.25
            qdiff = None
            same_q = False
        assert_same_tokenizer(ref_fp, cand_fp)
        if args.ref_logits and args.cand_logits:
            report = compare_cross_quant_logits(
                np.load(args.ref_logits),
                np.load(args.cand_logits),
                ref_tokenizer=ref_fp,
                cand_tokenizer=cand_fp,
                cand_effective_bpw=args.cand_bpw if args.cand_bpw is not None else cand_bpw,
                same_quant=same_q,
                quant_diff=qdiff,
            )
            print(json.dumps(report, indent=2, ensure_ascii=False))
            return 0 if report["passed"] else 1
        summary = {
            "tokenizer_match": True,
            "vocab_size": ref_fp.vocab_size,
            "vocab_sha256": ref_fp.vocab_sha256,
            "ref_effective_bpw": ref_bpw,
            "cand_effective_bpw": args.cand_bpw if args.cand_bpw is not None else cand_bpw,
            "quant_diff": qdiff,
        }
        print(json.dumps(summary, indent=2, ensure_ascii=False))
        return 0
    if args.cmd == "selftest":
        report = run_selftest()
        print(json.dumps(report, indent=2, ensure_ascii=False))
        return 0 if report["ok"] else 1
    return 1


if __name__ == "__main__":
    raise SystemExit(main())

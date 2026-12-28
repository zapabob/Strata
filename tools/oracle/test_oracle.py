"""Comprehensive test suite for the Hakua / Strata Cleanroom Oracle Reference Suite.

Runnable with either ``python -m unittest tools/oracle/test_oracle.py -v``
or ``python -m pytest tools/oracle/test_oracle.py -v``.
"""
from __future__ import annotations

import contextlib
import io
import struct
import unittest

import numpy as np

from tools.oracle.catalog import inspect_gguf_header, inspect_hf_config, list_catalog, lookup_model
from tools.oracle.chips import chips_dynamic_quant_plan, orthogonalize_weight_direction, parse_hf_gguf_filename
from tools.oracle.cli import main as cli_main, run_selftest
from tools.oracle.cross_quant import (
    assert_same_tokenizer,
    compare_cross_quant_logits,
    diff_gguf_quant_maps,
    inspect_gguf_for_cross_quant,
    select_quant_tolerance,
    tokenizer_fingerprint_from_vocab,
)
from tools.oracle.dflash2 import (
    depthwise_causal_conv1d,
    dflash2_context_project,
    selector_codebook_gather,
    verify_draft_block_greedy,
    verify_draft_block_stochastic,
)
from tools.oracle.dsa import (
    dsa_lightning_indexer_scores,
    dsa_sparse_mla_forward,
    mla_absorbed_forward,
    mla_absorbed_scores,
    mla_unabsorbed_scores,
)
from tools.oracle.engines_extra import (
    gdn_step_ref,
    mamba2_step_ref,
    mhc_mix_ref,
    pq2_dequantize,
    pq2_quantize,
    sigmoid_moe_ref,
    sinkhorn_knopp,
    spin8_kv_dequantize,
    spin8_kv_quantize,
    universal_block_forward,
)
from tools.oracle.flash_attention4 import apply_rope, attention_exact_fp64, flash_attention4_forward
from tools.oracle.gsq_rco import (
    dequantize_gsq,
    gsq_rco_tensor_plan,
    gsq_rco_vec_dot,
    gsq_rco_vec_dot_fused,
    hadamard_matrix,
    quantize_gsq,
    rco_rotate_2d,
    rco_unrotate_2d,
)
from tools.oracle.loop import glm_loop_forward, inkling_loop_entropy_forward, shannon_entropy
from tools.oracle.mtp import MtpLayerWeights, mtp_draft_chain_greedy, verify_mtp_chain
from tools.oracle.parity import evaluate_parity_gate, hidden_stage_error, kl_divergence, top1_agreement, topk_jaccard
from tools.oracle.qsa import qsa_attention_ref, select_qsa_positions, top_k_indices


def _make_minimal_gguf(arch: str, tensors: list[tuple[str, list[int], int]]) -> io.BytesIO:
    buf = io.BytesIO()
    buf.write(b"GGUF")
    kv_items = [("general.architecture", arch), ("general.name", f"test-{arch}")]
    buf.write(struct.pack("<IQQ", 3, len(tensors), len(kv_items)))
    for k, v in kv_items:
        kb, vb = k.encode(), v.encode()
        buf.write(struct.pack("<Q", len(kb)) + kb)
        buf.write(struct.pack("<I", 8))  # STRING
        buf.write(struct.pack("<Q", len(vb)) + vb)
    for tname, dims, qtype in tensors:
        tb = tname.encode()
        buf.write(struct.pack("<Q", len(tb)) + tb)
        buf.write(struct.pack("<I", len(dims)))
        for d in dims:
            buf.write(struct.pack("<Q", d))
        buf.write(struct.pack("<IQ", qtype, 0))
    buf.seek(0)
    return buf


class OracleReferenceTests(unittest.TestCase):
    def test_catalog_covers_upstream_and_hakua_custom(self) -> None:
        upstream = list_catalog(source="upstream")
        custom = list_catalog(source="hakua-custom")
        self.assertGreaterEqual(len(upstream), 9)
        self.assertGreaterEqual(len(custom), 5)
        for key in (
            "qwen3.8-flash-next", "qwen4-35b-a3b", "nemochonk", "glimmer",
            "dsv41", "hy4", "inkling2", "ling32", "glm54", "qwen35", "ergo", "chips", "universal",
        ):
            self.assertIsNotNone(lookup_model(key), f"Missing catalog lookup for {key}")

    def test_inspect_hf_config_classifies_all_features(self) -> None:
        cfg = {
            "model_type": "glm_loop",
            "architectures": ["GlmLoopForCausalLM"],
            "hidden_size": 4096,
            "num_attention_heads": 32,
            "num_key_value_heads": 8,
            "kv_lora_rank": 512,
            "qk_nope_head_dim": 128,
            "qk_rope_head_dim": 64,
            "index_n_heads": 16,
            "index_head_dim": 64,
            "index_topk": 2048,
            "loop_count": 2,
            "num_nextn_predict_layers": 1,
            "dflash_config": {"target_layer_ids": [1, 10], "selector_top_k": 4, "mask_token_id": 0},
            "quantization_config": {"quant_method": "gsq-rco"},
        }
        info = inspect_hf_config(cfg)
        self.assertEqual(info["matched_catalog_id"], "glm-5.4-loop")
        for feat in ("mla", "dsa", "loop", "mtp", "dflash2", "gsq_rco", "fa4"):
            self.assertIn(feat, info["features"])

    def test_inspect_gguf_header_detects_mixed_quant(self) -> None:
        stream = _make_minimal_gguf(
            "deepseek41",
            [
                ("token_embd.weight", [4096, 128], 23),
                ("blk.0.ffn_gate_exps.weight", [4096, 128], 29),
                ("blk.0.attn_norm.weight", [4096], 0),
            ],
        )
        meta = inspect_gguf_header(stream)
        self.assertEqual(meta["architecture"], "deepseek41")
        self.assertEqual(meta["matched_catalog_id"], "deepseek-v4.1-flash-1214")
        self.assertTrue(meta["mixed_quant"])
        self.assertEqual(meta["qtype_counts"], {"F32": 1, "IQ1_M": 1, "IQ4_XS": 1})

    def test_gsq_rco_fused_dot_equals_dequant_dot(self) -> None:
        rng = np.random.default_rng(42)
        w = rng.standard_normal((32, 64))
        x = rng.standard_normal(64)
        for scheme in ("GSQ1_S", "GSQ2_XXS", "GSQ4_XS", "GSQ8_0"):
            qb = quantize_gsq(w, scheme, group_size=32, rco_block=32)
            y_deq = gsq_rco_vec_dot(qb, x)
            y_fused = gsq_rco_vec_dot_fused(qb, x)
            self.assertLess(float(np.max(np.abs(y_deq - y_fused))), 1e-12)
            if scheme == "GSQ8_0":
                self.assertLess(float(np.max(np.abs(w - dequantize_gsq(qb)))), 0.05)

    def test_gsq_rco_2d_orthogonality_and_plan(self) -> None:
        h = hadamard_matrix(16)
        self.assertLess(float(np.max(np.abs(h.T @ h - np.eye(16)))), 1e-13)
        w = np.random.default_rng(1).standard_normal((32, 64))
        self.assertLess(float(np.max(np.abs(w - rco_unrotate_2d(rco_rotate_2d(w, 16, 32), 16, 32)))), 1e-12)
        plan = gsq_rco_tensor_plan(
            ["token_embd.weight", "blk.0.ffn_gate_inp.weight", "blk.0.ffn_up_exps.weight", "output.weight"],
            target_tier="IQ1_S",
        )
        self.assertEqual(plan["blk.0.ffn_gate_inp.weight"], "F32")
        self.assertEqual(plan["blk.0.ffn_up_exps.weight"], "IQ1_S")
        self.assertEqual(plan["output.weight"], "Q6_K")

    def test_dflash2_and_mtp_lossless_verification(self) -> None:
        rng = np.random.default_rng(7)
        self.assertEqual(depthwise_causal_conv1d(rng.standard_normal((10, 8)), rng.standard_normal((8, 3))).shape, (10, 8))
        self.assertEqual(dflash2_context_project(rng.standard_normal((6, 32)), rng.standard_normal((16, 32)), np.ones(16)).shape, (6, 16))
        self.assertEqual(selector_codebook_gather(rng.standard_normal((8, 16)), np.array([1, 2]), selq4=True).shape, (2, 16))

        target = rng.standard_normal((5, 20))
        perfect_draft = [int(np.argmax(target[i])) for i in range(4)]
        res = verify_draft_block_greedy(perfect_draft, target)
        self.assertEqual(res.num_accepted, 4)
        self.assertEqual(res.acceptance_rate, 1.0)
        broken = list(perfect_draft)
        broken[2] = (broken[2] + 1) % 20
        res2 = verify_draft_block_greedy(broken, target)
        self.assertEqual(res2.num_accepted, 2)
        self.assertEqual(res2.bonus_token, int(np.argmax(target[2])))

        res_s = verify_draft_block_stochastic(perfect_draft, target[:4], target, rng)
        self.assertEqual(res_s.num_accepted, 4)

        emb = rng.standard_normal((24, 16)) * 0.2
        head = rng.standard_normal((24, 16)) * 0.2
        layers = [MtpLayerWeights(np.ones(16), np.ones(16), rng.standard_normal((16, 32)) * 0.1, np.ones(16)) for _ in range(3)]
        toks, dlog = mtp_draft_chain_greedy(rng.standard_normal(16), 3, emb, head, layers)
        tlog = np.vstack([dlog, rng.standard_normal((1, 24))])
        self.assertEqual(verify_mtp_chain(toks, tlog).num_accepted, 3)

    def test_qsa_matches_cpp_indexer_semantics(self) -> None:
        scores = np.array([0.5, float("nan"), 3.0, 3.0, float("inf"), 1.0, 3.0])
        self.assertEqual(top_k_indices(scores, 3, guard=True), [2, 3, 6])
        self.assertEqual(top_k_indices(scores, 2, guard=False), [2, 4])
        sel = select_qsa_positions(np.arange(50, dtype=float), budget=10, n_sink=2, n_tail=3)
        self.assertEqual(sel[:2], [0, 1])
        self.assertEqual(sel[-3:], [47, 48, 49])
        self.assertEqual(len(sel), 10)
        out, picked = qsa_attention_ref(np.ones(8), np.ones((20, 8)), np.ones((20, 8)), budget=8, n_sink=2, n_tail=2)
        self.assertTrue(np.allclose(out, np.ones(8)))
        self.assertEqual(len(picked), 8)

    def test_dsa_and_absorbed_mla_equivalence(self) -> None:
        rng = np.random.default_rng(11)
        qn, qr = rng.standard_normal((4, 16)), rng.standard_normal((4, 8))
        ckv, kr = rng.standard_normal((32, 12)), rng.standard_normal((32, 8))
        wuk, wuv = rng.standard_normal((4, 16, 12)), rng.standard_normal((4, 16, 12))
        self.assertLess(float(np.max(np.abs(mla_unabsorbed_scores(qn, qr, ckv, kr, wuk) - mla_absorbed_scores(qn, qr, ckv, kr, wuk)))), 1e-11)
        full_out = mla_absorbed_forward(qn, qr, ckv, kr, wuk, wuv)
        sparse_out, sel = dsa_sparse_mla_forward(qn, qr, ckv, kr, wuk, wuv, rng.standard_normal((4, 8)), rng.standard_normal((32, 8)), np.ones(4), topk=32)
        self.assertEqual(sel, list(range(32)))
        self.assertLess(float(np.max(np.abs(full_out - sparse_out))), 1e-12)
        self.assertEqual(dsa_lightning_indexer_scores(np.ones((2, 4)), -np.ones((5, 4)), np.ones(2)).tolist(), [0.0] * 5)

    def test_loop_glm_and_inkling_entropy_guard(self) -> None:
        trace = glm_loop_forward(np.ones(8), pre_fn=lambda v: v, loop_fn=lambda v, c: v * (c + 1), post_fn=lambda v: v, num_cycles=2, cycle_gate_logits=np.array([0.0, 0.0]))
        self.assertEqual(trace.steps_executed, 2)
        self.assertFalse(trace.stopped_early)
        head = np.eye(8) * 30.0
        t_early = inkling_loop_entropy_forward(np.eye(8)[0], loop_step_fn=lambda v, s: v, lm_head=head, max_steps=4, min_steps=1, entropy_threshold=0.05)
        self.assertTrue(t_early.stopped_early)
        self.assertEqual(t_early.steps_executed, 1)
        self.assertLess(shannon_entropy(np.eye(8)[0] * 30.0), 0.01)

    def test_flash_attention4_matches_exact_fp64(self) -> None:
        rng = np.random.default_rng(99)
        q = apply_rope(rng.standard_normal((29, 6, 16)), np.arange(29), theta=500000.0, yarn_scale=2.0)
        k = apply_rope(rng.standard_normal((29, 2, 16)), np.arange(29), theta=500000.0, yarn_scale=2.0)
        v = rng.standard_normal((29, 2, 16))
        for sw in (None, 8):
            for cap in (None, 25.0):
                ref = attention_exact_fp64(q, k, v, causal=True, sliding_window=sw, softcap=cap)
                fa4 = flash_attention4_forward(q, k, v, block_q=7, block_kv=5, causal=True, sliding_window=sw, softcap=cap)
                self.assertLess(float(np.max(np.abs(ref - fa4))), 1e-12)

    def test_chips_abliteration_and_filename_parser(self) -> None:
        d1 = parse_hf_gguf_filename("Muse-Glimmer-1.5-30B-CHiPS-Abliterated-UD-IQ4_XS.gguf")
        self.assertTrue(d1.is_chips and d1.is_abliterated and d1.quant_tag == "UD-IQ4_XS" and d1.shard_total is None)
        d2 = parse_hf_gguf_filename("DeepSeek-V4.1-Flash-1214-GSQ-RCO-IQ1_M-00001-of-00005.gguf")
        self.assertTrue(d2.is_gsq_rco and d2.quant_tag == "IQ1_M" and d2.shard_index == 1 and d2.shard_total == 5)
        rng = np.random.default_rng(5)
        w, r = rng.standard_normal((24, 24)), rng.standard_normal(24)
        self.assertLess(float(np.linalg.norm(orthogonalize_weight_direction(w, r, axis=1) @ r)), 1e-12)
        self.assertLess(float(np.linalg.norm(r @ orthogonalize_weight_direction(w, r, axis=0))), 1e-12)
        plan = chips_dynamic_quant_plan(["v_proj.vision.weight", "blk.0.attn_q.weight", "blk.0.ffn_down_exps.weight"])
        self.assertEqual(plan["v_proj.vision.weight"], "F16")
        self.assertEqual(plan["blk.0.attn_q.weight"], "Q8_0")
        self.assertEqual(plan["blk.0.ffn_down_exps.weight"], "IQ4_XS")

    def test_extra_engine_primitives_and_parity(self) -> None:
        rng = np.random.default_rng(123)
        m = sinkhorn_knopp(rng.standard_normal((4, 4)))
        self.assertTrue(np.allclose(np.sum(m, axis=0), 1.0, atol=1e-6))
        self.assertTrue(np.allclose(np.sum(m, axis=1), 1.0, atol=1e-6))
        s_g, y_g = gdn_step_ref(np.zeros((2, 8, 8)), rng.standard_normal((2, 8)), rng.standard_normal((2, 8)), rng.standard_normal((2, 8)), np.full(2, 0.8), np.full(2, 0.4))
        self.assertEqual(s_g.shape, (2, 8, 8))
        self.assertEqual(y_g.shape, (2, 8))
        s_m, y_m = mamba2_step_ref(np.zeros((2, 8, 4)), rng.standard_normal((2, 8)), np.full(2, 0.8), rng.standard_normal((2, 4)), rng.standard_normal((2, 4)), np.ones(2), np.full(2, 0.1))
        self.assertEqual(s_m.shape, (2, 8, 4))
        self.assertEqual(y_m.shape, (2, 8))
        kv = rng.standard_normal((4, 32))
        q, sc = spin8_kv_quantize(kv, block_size=32)
        self.assertLess(float(np.max(np.abs(kv - spin8_kv_dequantize(q, sc, block_size=32)))), 0.05)
        self.assertEqual(mhc_mix_ref(rng.standard_normal((4, 8)), rng.standard_normal((4, 4)), np.zeros(4), np.zeros(4), lambda v: v).shape, (4, 8))
        out, idx, w = sigmoid_moe_ref(rng.standard_normal(8), rng.standard_normal((5, 8)), [lambda v: v for _ in range(5)], top_k=2)
        self.assertEqual(out.shape, (8,))
        self.assertEqual(len(idx), 2)
        self.assertLess(abs(float(np.sum(w)) - 1.0), 1e-12)
        cents = rng.standard_normal((4, 4, 4))
        self.assertEqual(pq2_dequantize(pq2_quantize(rng.standard_normal((2, 16)), cents), cents).shape, (2, 16))
        blk = universal_block_forward(rng.standard_normal(8), pre_mixer_norm_w=np.ones(8), mixer_fn=lambda v: v, ffn_norm_w=np.ones(8), ffn_fn=lambda v: v, post_attn_norm_w=np.ones(8))
        self.assertEqual(set(blk.keys()), {"mixer_out", "post_mixer", "ffn_out", "output"})

        logits = rng.standard_normal((4, 128))
        self.assertLess(kl_divergence(logits, logits), 1e-12)
        self.assertEqual(top1_agreement(logits, logits), 1.0)
        self.assertEqual(topk_jaccard(logits, logits, k=32), 1.0)
        self.assertAlmostEqual(hidden_stage_error(logits, logits)["cosine_sim"], 1.0)
        self.assertTrue(evaluate_parity_gate("id", logits, logits).passed)

    def test_cross_quant_and_mixed_quant_same_tokenizer(self) -> None:
        def _gguf_with_tok(tokens: list[str], tensors: list[tuple[str, list[int], int]]) -> io.BytesIO:
            buf = io.BytesIO()
            buf.write(b"GGUF")
            buf.write(struct.pack("<IQQ", 3, len(tensors), 4))
            # general.architecture
            for k, v in (("general.architecture", "muse-glimmer"), ("tokenizer.ggml.model", "gpt2")):
                kb, vb = k.encode(), v.encode()
                buf.write(struct.pack("<Q", len(kb)) + kb + struct.pack("<I", 8) + struct.pack("<Q", len(vb)) + vb)
            # bos_token_id
            kb = b"tokenizer.ggml.bos_token_id"
            buf.write(struct.pack("<Q", len(kb)) + kb + struct.pack("<II", 4, 1))
            # tokenizer.ggml.tokens (STRING ARRAY)
            kb = b"tokenizer.ggml.tokens"
            buf.write(struct.pack("<Q", len(kb)) + kb + struct.pack("<IIQ", 9, 8, len(tokens)))
            for t in tokens:
                tb = t.encode()
                buf.write(struct.pack("<Q", len(tb)) + tb)
            for tname, dims, qtype in tensors:
                tb = tname.encode()
                buf.write(struct.pack("<Q", len(tb)) + tb + struct.pack("<I", len(dims)))
                for d in dims:
                    buf.write(struct.pack("<Q", d))
                buf.write(struct.pack("<IQ", qtype, 0))
            buf.seek(0)
            return buf

        vocab = [f"tok_{i}" for i in range(64)]
        # Reference: Q8_0 (8.5 bpw); Candidate: GSQ-RCO mixed quant (Q8_0 attn + IQ1_M experts)
        ref_g = _gguf_with_tok(vocab, [("blk.0.attn_q.weight", [64, 64], 8), ("blk.0.ffn_gate_exps.weight", [256, 64], 8)])
        cand_g = _gguf_with_tok(vocab, [("blk.0.attn_q.weight", [64, 64], 8), ("blk.0.ffn_gate_exps.weight", [256, 64], 29)])
        ref_fp, ref_t, ref_bpw = inspect_gguf_for_cross_quant(ref_g)
        cand_fp, cand_t, cand_bpw = inspect_gguf_for_cross_quant(cand_g)
        assert_same_tokenizer(ref_fp, cand_fp)
        self.assertGreater(ref_bpw, 8.0)
        self.assertLess(cand_bpw, 3.5)

        qdiff = diff_gguf_quant_maps(ref_t, cand_t)
        self.assertEqual(qdiff["identical_qtype_tensors"], 1)
        self.assertEqual(qdiff["changed_qtype_tensors"], 1)
        self.assertEqual(qdiff["changes_sample"]["blk.0.ffn_gate_exps.weight"], {"ref": "Q8_0", "cand": "IQ1_M"})

        # Different tokenizer must be refused
        bad_fp = tokenizer_fingerprint_from_vocab([f"other_{i}" for i in range(64)])
        with self.assertRaises(ValueError):
            assert_same_tokenizer(ref_fp, bad_fp)

        # Cross-quant logits comparison with realistic quantization perturbation passes mid/low-bit gate
        rng = np.random.default_rng(77)
        ref_logits = rng.standard_normal((16, 64)) * 3.0
        cand_logits = ref_logits + rng.standard_normal((16, 64)) * 0.15
        rep = compare_cross_quant_logits(
            ref_logits, cand_logits,
            ref_tokenizer=ref_fp, cand_tokenizer=cand_fp,
            cand_effective_bpw=cand_bpw, quant_diff=qdiff,
        )
        self.assertTrue(rep["passed"])
        self.assertTrue(rep["tokenizer_match"])
        self.assertEqual(select_quant_tolerance(1.75).tier, "ultra-low-bit (<2 bpw)")

    def test_hierarchical_o1_kv_cody_waite_and_abstention_oracle(self) -> None:
        import math
        from tools.oracle import (
            apply_cody_waite_rope_fp64,
            cayley_rotate_pair_fp64,
            dual_abstention_recall_fp64,
            mass_corrected_attention_fp64,
        )
        # 1. 500M horizon FP64 Cody-Waite RoPE: 32/32 distinct phases & exact roundtrip
        x = np.array([1.0, 0.0] * 16, dtype=np.float64)
        phases = set()
        for r in range(32):
            pos = 500_000_000 + r
            rot = apply_cody_waite_rope_fp64(x, pos, theta=1_000_000.0, sign=+1)
            back = apply_cody_waite_rope_fp64(rot, pos, theta=1_000_000.0, sign=-1)
            self.assertLess(float(np.max(np.abs(back - x))), 1e-12)
            phases.add(round(float(rot[0]), 6))
        self.assertEqual(len(phases), 32)

        # 2. +log(m_r) mass-corrected attention matches repeated unmerged tokens exactly
        rng = np.random.default_rng(7)
        q0 = rng.standard_normal(16)
        k_a, v_a = rng.standard_normal(16), rng.standard_normal(16)
        k_b, v_b = rng.standard_normal(16), rng.standard_normal(16)
        expanded = mass_corrected_attention_fp64(
            q0, np.stack([k_a, k_a, k_a, k_a, k_b]), np.stack([v_a, v_a, v_a, v_a, v_b]), np.ones(5)
        )
        merged = mass_corrected_attention_fp64(
            q0, np.stack([k_a, k_b]), np.stack([v_a, v_b]), np.array([4.0, 1.0])
        )
        self.assertLess(float(np.max(np.abs(expanded - merged))), 1e-12)

        # 3. Dual Abstention Gate & Julietta Cayley norm preservation
        anchors = np.eye(8, dtype=np.float64)[:3]
        hit = dual_abstention_recall_fp64(anchors[1], anchors, np.array([True, True, True]))
        self.assertFalse(hit.abstained)
        self.assertEqual(hit.matched_index, 1)
        revoked = dual_abstention_recall_fp64(anchors[1], anchors, np.array([True, False, True]))
        self.assertTrue(revoked.abstained)
        c0, c1 = 0.6, 0.8
        for _ in range(500):
            c0, c1 = cayley_rotate_pair_fp64(c0, c1, 0.13)
        self.assertLess(abs(math.hypot(c0, c1) - 1.0), 1e-12)

    def test_p0_ownership_and_relative_phase(self) -> None:
        from tools.oracle import HierarchicalO1KvOracle, apply_cody_waite_rope_fp64 as rotate

        zero = np.zeros(32)
        for pinned in (False, True):
            cache = HierarchicalO1KvOracle(head_dim=32, sink_slots=4, window_slots=8)
            for i in range(21):
                pin = pinned and i == 4
                cache.ingest(i, zero, np.full(32, float(i == 4)), key_id=int(pin), salience=float(pin))
                if i >= 12:
                    for cold in (True, False):
                        with self.subTest(n=i + 1, pinned=pinned, cold=cold):
                            np.testing.assert_allclose(
                                cache.attend(zero, i + 1, include_sparse_cold=cold),
                                1 / (i + 1), atol=1e-14, rtol=0,
                            )

        cache = HierarchicalO1KvOracle(head_dim=32, sink_slots=0, window_slots=1)
        e = np.eye(32)[0]
        for i in range(2):
            cache.ingest(i, rotate(e, i), e * i)
        expected = 1 / (1 + np.exp((np.cos(2) - np.cos(1)) / np.sqrt(32)))
        for delta in (0, 1, 3, -4):
            cache.rebase_epoch(delta)
            query = rotate(e, 2 - cache.epoch_offset)
            np.testing.assert_allclose(cache.attend(query, 2), expected * e, atol=1e-14, rtol=0)
        cache.tombstone_range(0, 1)
        np.testing.assert_allclose(cache.attend(query, 2), e)

    def test_p0_vault_rejection_overwrite_and_epoch_ingest(self) -> None:
        from tools.oracle import HierarchicalO1KvOracle, apply_cody_waite_rope_fp64 as rotate

        cache = HierarchicalO1KvOracle(
            head_dim=8, sink_slots=0, window_slots=1, needle_vault_slots=4, sparse_cold_budget=0
        )
        z = np.zeros(8)
        for i in range(6):
            cache.ingest(i, z, np.full(8, float(i == 4)), key_id=i + 1, salience=0.95 if i < 4 else 0.8)
        self.assertIsNone(cache.needle_vault.recall_o1(5))
        np.testing.assert_allclose(cache.attend(z, 6), 1 / 6)
        cache.tombstone_range(0, 1)
        cache.ingest(6, z, z, key_id=2, salience=1.0)
        cache.ingest(7, z, z)
        entries = cache.needle_vault.active_entries()
        self.assertEqual([e["pos"] for e in entries if e["hash"] == 2], [6])

        cache = HierarchicalO1KvOracle(head_dim=8, sink_slots=0, window_slots=1)
        rng = np.random.default_rng(20261228)
        keys, values = rng.normal(size=(2, 4, 8))
        q = rng.normal(size=8)
        for i in range(4):
            cache.rebase_epoch(i * 29)
            cache.ingest(i, rotate(keys[i], i - cache.epoch_offset), values[i])
            logits = np.array([rotate(q, i + 1) @ rotate(keys[j], j) for j in range(i + 1)]) / np.sqrt(8)
            w = np.exp(logits - logits.max())
            ref = (w @ values[: i + 1]) / w.sum()
            got = cache.attend(rotate(q, i + 1 - cache.epoch_offset), i + 1)
            np.testing.assert_allclose(got, ref, rtol=0, atol=2e-13)

    def test_strided4_hyperbolic_sbox8_and_needle_vault_oracle(self) -> None:
        from tools.oracle import (
            HierarchicalO1KvOracle,
            apply_cody_waite_rope_fp64,
            fit_strided4_tile_fp64,
            mass_corrected_attention_fp64,
            qbox_kbox_upper_bound_fp64,
            strided4_hyperbolic_attention_fp64,
        )

        rng = np.random.default_rng(2026)
        d = 32
        u = np.array([-1.5, -0.5, 0.5, 1.5], dtype=np.float64)[:, None]

        # 1. Exact closed-form 4-token hyperbolic tile identity vs 4 expanded linear tokens (< 1e-13)
        mu_k1, dk1 = rng.standard_normal(d), rng.standard_normal(d) * 0.4
        mu_v1, dv1 = rng.standard_normal(d), rng.standard_normal(d) * 0.4
        mu_k2, dk2 = rng.standard_normal(d), rng.standard_normal(d) * 0.4
        mu_v2, dv2 = rng.standard_normal(d), rng.standard_normal(d) * 0.4
        k_toks = np.vstack([mu_k1 + u * dk1, mu_k2 + u * dk2])
        v_toks = np.vstack([mu_v1 + u * dv1, mu_v2 + u * dv2])
        f1 = fit_strided4_tile_fp64(k_toks[:4], v_toks[:4])
        f2 = fit_strided4_tile_fp64(k_toks[4:], v_toks[4:])
        q0 = rng.standard_normal(d)
        exact_8 = mass_corrected_attention_fp64(q0, k_toks, v_toks, np.ones(8))
        hyp_2 = strided4_hyperbolic_attention_fp64(
            q0,
            np.stack([f1[0], f2[0]]),
            np.stack([f1[1], f2[1]]),
            np.stack([f1[2], f2[2]]),
            np.stack([f1[3], f2[3]]),
            np.array([4.0, 4.0]),
        )
        centroid_2 = mass_corrected_attention_fp64(
            q0, np.stack([f1[0], f2[0]]), np.stack([f1[2], f2[2]]), np.array([4.0, 4.0])
        )
        self.assertLess(float(np.max(np.abs(exact_8 - hyp_2))), 1e-13)
        self.assertGreater(float(np.max(np.abs(exact_8 - centroid_2))), 1e-2)

        # 2. QBox x KBox upper-bound soundness across 64 random points inside box
        k_lo, k_hi = f1[4], f1[5]
        ub = qbox_kbox_upper_bound_fp64(q0, k_lo, k_hi)
        for _ in range(64):
            alpha_mix = rng.uniform(0.0, 1.0, size=d)
            k_in = k_lo + alpha_mix * (k_hi - k_lo)
            self.assertGreaterEqual(ub + 1e-12, float(q0 @ k_in))

        # 3. End-to-end HierarchicalO1KvOracle: SalienceNeedleVault + SBOX-8 cold recall + tombstoning
        oracle = HierarchicalO1KvOracle(
            head_dim=d,
            sink_slots=4,
            window_slots=8,
            tier_m_slots=4,
            needle_vault_slots=16,
            cold_tile_slots=32,
            sparse_cold_budget=4,
            refresh_interval=16,
        )
        needle_k0 = rng.standard_normal(d)
        needle_v = rng.standard_normal(d) * 5.0
        for pos in range(180):
            if pos == 25:
                k_rot = apply_cody_waite_rope_fp64(needle_k0, pos, sign=+1)
                oracle.ingest(pos, k_rot, needle_v, key_id=0xBEEF, salience=0.95)
            else:
                k_rot = apply_cody_waite_rope_fp64(rng.standard_normal(d) * 0.2, pos, sign=+1)
                oracle.ingest(pos, k_rot, rng.standard_normal(d) * 0.2)

        recalled = oracle.needle_vault.recall_o1(0xBEEF)
        self.assertIsNotNone(recalled)
        assert recalled is not None
        self.assertEqual(recalled["pos"], 25)
        self.assertLess(float(np.max(np.abs(recalled["v"] - needle_v))), 1e-12)

        q_rot = apply_cody_waite_rope_fp64(needle_k0 * 4.0, 180, sign=+1)
        out_with_vault = oracle.attend(q_rot, 180, include_sparse_cold=True)
        cos_needle = float(out_with_vault @ needle_v) / (
            float(np.linalg.norm(out_with_vault)) * float(np.linalg.norm(needle_v)) + 1e-12
        )
        self.assertGreater(cos_needle, 0.90)

        oracle.tombstone_range(20, 30)
        self.assertIsNone(oracle.needle_vault.recall_o1(0xBEEF))

    def test_cli_selftest_and_commands(self) -> None:
        self.assertTrue(run_selftest()["ok"])
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            self.assertEqual(cli_main(["list", "--feature", "dsa"]), 0)
            self.assertEqual(cli_main(["show", "glm54"]), 0)
            self.assertEqual(cli_main(["selftest", "--json"]), 0)
        self.assertIn('"ok": true', buf.getvalue())


if __name__ == "__main__":
    unittest.main()

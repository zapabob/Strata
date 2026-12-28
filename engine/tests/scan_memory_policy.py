"""Reproducible local HakuaMemory probe. Synthetic only, no live store or network."""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import tempfile

WHEEL = "05fb5c4da6bb1223cbb05e41bda9173c13a426a72b95690ce114547b7e91f0d8"


def require(value, message):
    if not value:
        raise ValueError(message)


def probe(wheel):
    require(hashlib.sha256(wheel.read_bytes()).hexdigest() == WHEEL, "unexpected 0.5.1 artifact")
    sys.path.insert(0, str(wheel.resolve()))
    from hakua_memory.ebbinghaus.store import EbbinghausMemoryStore
    from hakua_memory.rag.contradiction import detect_contradictions
    from hakua_memory.rag.models import Document, Chunk
    from hakua_memory.rag.store import DocumentStore
    from hakua_memory.semantic_graph.retrieval import rank_nodes

    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "terminal"))
    from serve import hakua_epistemic as guard

    cases = {
        "en_negation": ("GPU A can reuse this verified draft batch.",
                        "GPU A cannot reuse this verified draft batch.", "negation"),
        "ja_negation": ("検証済みの候補は再利用できる。", "検証済みの候補は再利用できない。", "negation"),
        "schedule": ("The GPU validation date is 2026-12-01.", "The GPU validation date is 2026-12-02.",
                     "date_mismatch"),
        "rate_change": ("The GPU test acceptance rate is 42%.", "The GPU test acceptance rate is 71%.", None),
        "decode_change": ("GPU decode speed was 28 tok/s.", "GPU decode speed was 100 tok/s.", None),
        "verbatim": ("Reuse requires a matching prefix.", "Reuse requires a matching prefix.", None),
        "contrast_only": ("however GPU A verifies all draft candidates.", "GPU A verifies all draft candidates.",
                          "direct_contrast"),
    }
    out = dict(version="0.5.1", sha256=WHEEL, synthetic=True, detections={})
    with tempfile.TemporaryDirectory() as tmp:
        decisions = out["summary_review"] = {}
        for name, (a, b) in {
            "ja_metric": ("テストAの速度は28 tok/sです。", "テストAの速度は100 tok/sです。"),
            "ja_polarity": ("テストAで再利用できる。", "テストAで再利用できない。"),
            "en_polarity": ("GPU A can reuse the new draft.", "GPU A cannot reuse the new draft."),
            "en_metric": ("GPU decode speed was 28 tok/s.", "GPU decode speed was 100 tok/s."),
        }.items():
            store = EbbinghausMemoryStore(Path(tmp) / (name+".db"))
            try:
                store.remember("[Strata turn fixture]\n"+a, tags=["strata", "consented"],
                               source="strata-local-summary")
                decisions[name] = [guard.guard_new_summary(store, s) for s in (a,b)]
                require(decisions[name] == ["duplicate", "contradiction"], name+str(decisions[name]))
                got = store.recall(a, limit=3, min_score=.32, reinforce=False)
                require(len(got)==1 and got[0]["belief_status"] == "current" and
                        got[0]["access_state"] == "accessible", "prior evidence modified")
            finally:
                store.close()
        for left, right in [
            ("Test A: 28 tok/s", "Test A: 28.0 tok/s"), ("Test A: 28 tok/s", "Test B: 100 tok/s"),
            ("Test A: 28 tok/s", "Test A: 100 GB/s"), ("RTX 3080: 28 tok/s", "RTX 5060: 100 tok/s"),
        ]:
            require(not guard.summaries_conflict(left, right), "mixed scopes")
        store = DocumentStore(Path(tmp) / "documents.db")
        try:
            for case, (left, right, expected) in cases.items():
                doc_ids = []
                for no, content in enumerate([left, right]):
                    doc = f"{case}_{no}"
                    store.insert_document(Document(doc, doc, "fixture://"+doc, "text"))
                    store.insert_chunk(Chunk("chunk_"+doc, doc, 0, content))
                    doc_ids.append(doc)
                found = detect_contradictions(store, document_ids=doc_ids)
                kinds = [x.contradiction_type for x in found]
                out["detections"][case] = kinds
                require(kinds == ([expected] if expected else []), f"{case} {kinds}")
                require(all(store.get_document(d) for d in doc_ids), "detection modified source documents")
        finally:
            store.close()

        # Only compare a deterministic replay with the same exact run identity.
        # An SLA, a different clock or a different GPU can yield another speed.
        # Never automatically retract either source of an ambiguous conflict.
        memory = EbbinghausMemoryStore(Path(tmp) / "synthetic.db")
        try:
            for text in ["GPU speed baseline", "GPU speed verification", "GPU speed counterexample"]:
                memory.remember(text, tags=["gpu", "speed"], source="fixture")
            memory.experience.record_retrieval_miss(
                query_hash=hashlib.sha256(b"GPU speed").hexdigest(), query_excerpt="GPU speed",
                query_cues=["gpu", "speed"], direct_best_score=0.)
            preview = memory.association_preview()["associations"][0]
            ids = [row["memory_id"] for row in preview["source_memories"]]
            candidate = memory.propose_insight(association_id=preview["association_id"],
                hypothesis="Run A emitted only token 7.", source_memory_ids=ids)
            cid = candidate["candidate_id"]
            try:
                memory.reject_insight(candidate_id=cid, reason="")
            except ValueError:
                out["empty_reason_refused"] = True
            else:
                raise AssertionError("empty reason accepted")
            # The run's confirmed first ID is the independent counterexample.
            run_tokens = [42, 7]
            require(run_tokens[0] != 7, "no counterexample")
            result = memory.reject_insight(candidate_id=cid, reason="Run A starts with confirmed ID 42.")
            out["insight_status"] = result["status"]
            require(result["status"] == "rejected", "candidate not rejected")
            current = memory.recall("GPU speed", limit=5, min_score=.01, reinforce=False)
            require(set(ids).issubset({r["memory_id"] for r in current if r["belief_status"] == "current"}),
                    "evidence disappeared")
            out["source_memories_unchanged"] = len(ids)
        finally:
            memory.close()
        rows = [dict(status=s, updated_at="2026-12-01T00:00:00Z") for s in
                ["accepted", "candidate", "rejected", "superseded"]]
        out["ranked_statuses"] = [r["status"] for r in rank_nodes(rows, top_k=4)]
        require(out["ranked_statuses"] == ["accepted"], "ranking admitted invalid entries")
    return out


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("wheel", type=Path)
    print(json.dumps(probe(parser.parse_args().wheel), indent=2))

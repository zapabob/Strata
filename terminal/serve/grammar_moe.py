"""Grammar Mixture-of-Experts (Grammar MoE) Router for Hakua / Strata CLI & GUI.

Routes structured-output generation across specialized grammar experts
(``json``, ``code``, ``math``, ``tool``, or custom ``name=path.gbnf`` specs)
without forcing a single monolithic GBNF across unrelated prompts.
"""
from __future__ import annotations

from dataclasses import asdict, dataclass
import re
from typing import Any

GRAMMAR_MOE_MODES = ("off", "auto", "strict")

BUILTIN_EXPERTS: dict[str, str] = {
    "json": 'root ::= object | array\nobject ::= "{" ws (pair ("," ws pair)*)? "}"\n',
    "code": 'root ::= fence | text\nfence ::= "```" [a-zA-Z0-9_+-]* "\\n" [^`]+ "```"\n',
    "math": 'root ::= expr\nexpr ::= [0-9a-zA-Z +\\-*/=().,^\\\\{}\\[\\]\\n]+\n',
    "tool": 'root ::= "{" "\\"name\\"" ":" string "," "\\"arguments\\"" ":" object "}"\n',
}

_EXPERT_HINTS: tuple[tuple[str, re.Pattern[str]], ...] = (
    ("tool", re.compile(r"\b(tool_call|function_call|call tool|invoke)\b", re.I)),
    ("json", re.compile(r"\b(json|schema|structured output|return an object)\b", re.I)),
    ("code", re.compile(r"\b(python|rust|c\+\+|cuda|typescript|implement|refactor|function)\b", re.I)),
    ("math", re.compile(r"\b(prove|equation|integral|matrix|theorem|calculate)\b", re.I)),
)


@dataclass(frozen=True)
class GrammarMoeDecision:
    mode: str
    selected_expert: str | None
    grammar: str | None
    experts_available: tuple[str, ...]

    def to_dict(self) -> dict[str, Any]:
        return asdict(self)


def normalize_grammar_moe_mode(value: Any) -> str:
    raw = str(value or "off").strip().lower()
    if raw in ("auto", "strict"):
        return raw
    return "off"


def parse_grammar_moe_experts(spec: str | None) -> dict[str, str]:
    """Parse ``json,code,math,tool`` or ``custom=path/to/rule.gbnf`` into a map."""
    text = str(spec or "").strip()
    if not text:
        return dict(BUILTIN_EXPERTS)
    result: dict[str, str] = {}
    for item in text.split(","):
        part = item.strip()
        if not part:
            continue
        if "=" in part:
            name, target = part.split("=", 1)
            name, target = name.strip().lower(), target.strip()
            if name and target:
                result[name] = target
        else:
            key = part.lower()
            if key in BUILTIN_EXPERTS:
                result[key] = BUILTIN_EXPERTS[key]
    return result or dict(BUILTIN_EXPERTS)


def route_grammar_expert(
    prompt: str,
    *,
    mode: str = "off",
    experts_spec: str | None = None,
    explicit_grammar: str | None = None,
) -> GrammarMoeDecision:
    """Route a prompt to the appropriate Grammar MoE expert."""
    norm_mode = normalize_grammar_moe_mode(mode)
    experts = parse_grammar_moe_experts(experts_spec)
    names = tuple(experts.keys())

    if explicit_grammar and str(explicit_grammar).strip():
        return GrammarMoeDecision(norm_mode, "explicit", str(explicit_grammar).strip(), names)
    if norm_mode == "off":
        return GrammarMoeDecision("off", None, None, names)

    for expert_name, pattern in _EXPERT_HINTS:
        if expert_name in experts and pattern.search(prompt or ""):
            return GrammarMoeDecision(norm_mode, expert_name, experts[expert_name], names)

    if norm_mode == "strict" and names:
        first = names[0]
        return GrammarMoeDecision(norm_mode, first, experts[first], names)
    return GrammarMoeDecision(norm_mode, None, None, names)


def grammar_moe_args(cfg: dict[str, Any]) -> list[str]:
    """Build CLI flags for Grammar MoE when enabled in run config."""
    mode = normalize_grammar_moe_mode(cfg.get("grammar_moe"))
    if mode == "off":
        return []
    existing = [str(a) for a in (cfg.get("args") or [])]
    out: list[str] = []
    if "--grammar-moe" not in existing:
        out.extend(["--grammar-moe", mode])
    spec = str(cfg.get("grammar_moe_experts") or "").strip()
    if spec and "--grammar-moe-experts" not in existing:
        out.extend(["--grammar-moe-experts", spec])
    return out

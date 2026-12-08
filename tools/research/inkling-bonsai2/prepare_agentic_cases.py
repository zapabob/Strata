"""Freeze original voxel coding and exact-length Inkling tool-call inputs."""

import argparse
import hashlib
from pathlib import Path
import sys

from tokenizers import Tokenizer

from benchmark_generation import read
from phase7_controls import immutable


PAGODA = """Write one standalone HTML file that draws an original voxel garden with a five-storey
Japanese pagoda. Draw five separate roofs whose footprints get smaller with height, add
structural posts, a stone path, a small pond and flowering trees. Generate the geometry
in code. Use a canvas with an isometric or perspective camera and provide working
rotate, zoom and reset controls. The file must work offline without assets or imports.
Return the complete file in one HTML code block. You may use either Canvas 2D or WebGL."""

LABELS = ("ALPHA", "BRAVO", "CHARLIE")
TOOL = {"type": "function", "function": {
    "name": "verify_receipts", "description": "Validate the three workspace receipt codes.",
    "parameters": {"type": "object",
                   "properties": {label: {"type": "string"} for label in LABELS},
                   "required": list(LABELS), "additionalProperties": False},
}}
TOOL_REQUEST = (
    "\nEnd of workspace transcript. Find the exact ALPHA, BRAVO and CHARLIE receipt codes. "
    "Call verify_receipts once with those three codes. After the tool replies, "
    "give its confirmation value exactly as your visible final answer."
)


def prepare(source, prior_cases, out):
    out.mkdir(parents=True, exist_ok=True)
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "terminal"))
    from serve.frontend import ChatTemplate

    tokenizer = Tokenizer.from_file(str(source / "tokenizer.json"))
    template = ChatTemplate(source / "chat_template.jinja")

    def encode(text):
        return tokenizer.encode(text, add_special_tokens=False).ids

    def render(messages, tools=None):
        return template.render(messages, tools=tools, reasoning_effort="none")

    messages = [{"role": "user", "content": PAGODA}]
    immutable(out / "pagoda.json", dict(messages=messages, input_ids=encode(render(messages)),
                                       output_budget=4096, temperature=0,
                                       checks=["standalone offline HTML", "renders without runtime errors",
                                               "five descending roof tiers", "garden and pond present",
                                               "rotation, zoom and reset change the camera"]))
    for target in (1024, 98304, 131072):
        source_target = 512 if target == 1024 else target
        case = read(prior_cases / f"case-{source_target}.json")
        transcript = case["messages"][-1]["content"].rsplit("\nEnd of workspace transcript.", 1)[0]
        last_receipt = max(transcript.index(code) + len(code) for code in case["expected"].values())
        fixed = transcript[:last_receipt]
        tail_text = transcript[last_receipt:]
        if target == 1024:
            tail_text += "\nThe subsequent workspace note contains no additional receipt.\n" * 64
        tail = encode(tail_text)
        messages = [case["messages"][0], {"role": "user", "content": ""}]
        messages[-1]["content"] = fixed + TOOL_REQUEST
        estimate = target - len(encode(render(messages, [TOOL])))
        for shift in sorted(range(-40, 41), key=abs):
            count = estimate + shift
            if not 0 < count <= len(tail):
                continue
            messages[-1]["content"] = fixed + tokenizer.decode(tail[:count], skip_special_tokens=False) + TOOL_REQUEST
            prompt = render(messages, [TOOL])
            ids = encode(prompt)
            if len(ids) == target:
                break
        else:
            raise ValueError(f"Failed to fit the tool schema into exactly {target} prompt tokens")
        expected = case["expected"]
        if any(prompt.count(code) != 1 for code in expected.values()) or "verify_receipts" not in prompt:
            raise ValueError("A receipt code or the tool name is missing from the rendered prompt")
        confirmation = hashlib.sha256("|".join(expected[k] for k in LABELS).encode()).hexdigest()[:16]
        if confirmation in prompt:
            raise ValueError("Confirmation is already present in the model input")
        immutable(out / f"hermes-tools-{target}.json",
                  dict(messages=messages, tools=[TOOL], initial_prompt_tokens=target,
                       capacity=target + 2048, kv="k8v4", expected_arguments=expected,
                       expected_confirmation=confirmation,
                       prompt_sha256=hashlib.sha256(prompt.encode()).hexdigest()))
        print(f"Prepared {target} prompt tokens with the native template and tool schema", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("source", "prior-cases", "out"):
        parser.add_argument("--" + key, required=True, type=Path)
    args = parser.parse_args()
    prepare(args.source, args.prior_cases, args.out)

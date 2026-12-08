"""Run a frozen two-request tool round trip using Hermes Windows' API transport."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import time
from urllib.parse import urlparse

import requests

from benchmark_generation import local_server, read, save


def run(args):
    if urlparse(args.url).hostname != "127.0.0.1":
        raise ValueError("Use a loopback Strata endpoint for the tool benchmark")
    case = read(args.case)
    sys.path.insert(0, str(args.repo.resolve()))
    from agent.auxiliary_client import _create_openai_client

    health_response = requests.get(args.url + "/health", timeout=10)
    health_response.raise_for_status()
    health = health_response.json()
    if health.get("service") != "strata" or int(health["max_context"]) < case["capacity"]:
        raise ValueError("The native endpoint has insufficient context for the frozen two-request turn")
    properties = requests.get(args.url + "/props", timeout=10)
    properties.raise_for_status()
    receipt = {"health": health, "properties": properties.json(),
               "initial_prompt_tokens": case["initial_prompt_tokens"], "kv_requested": case["kv"]}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    save(args.output, receipt)
    client = _create_openai_client(api_key="local-benchmark", base_url=args.url + "/v1",
                                   timeout=14400., max_retries=0)
    try:
        models = client.models.list().data
        if len(models) != 1 or models[0].id != health["model"]:
            raise ValueError("The request would use an unexpected model")
        params = dict(model=models[0].id, tools=case["tools"], temperature=0, max_tokens=512,
                      extra_body={"chat_template_kwargs": {"reasoning_effort": "none"}})
        started = time.monotonic()
        first = client.chat.completions.create(
            messages=case["messages"], **{**params, "extra_body": {**params["extra_body"], "cache_prompt": False}})
        first_choice = first.choices[0]
        message = first_choice.message
        calls = message.tool_calls or []
        receipt.update(first=first.model_dump(), first_seconds=time.monotonic() - started)
        save(args.output, receipt)
        if not first.usage or first.usage.prompt_tokens != case["initial_prompt_tokens"]:
            raise ValueError("Observed prompt-token count differs from the frozen input")
        if len(calls) != 1 or first_choice.finish_reason != "tool_calls" or calls[0].function.name != "verify_receipts":
            raise ValueError("The model did not produce exactly one valid tool invocation")
        call = calls[0]
        arguments = json.loads(call.function.arguments)
        if arguments != case["expected_arguments"]:
            raise ValueError("Tool arguments did not match the retrieved receipts")
        confirmation = hashlib.sha256("|".join(arguments[k] for k in ("ALPHA", "BRAVO", "CHARLIE")).encode()).hexdigest()[:16]
        if confirmation != case["expected_confirmation"]:
            raise ValueError("The local read-only tool returned an unexpected confirmation")
        assistant = {"role": "assistant", "content": message.content, "tool_calls": [call.model_dump()]}
        tool = {"role": "tool", "tool_call_id": call.id, "content": json.dumps({"confirmation": confirmation})}
        started = time.monotonic()
        final = client.chat.completions.create(messages=[*case["messages"], assistant, tool],
                                               **params, tool_choice="none")
        answer = (final.choices[0].message.content or "").strip()
        receipt.update(final=final.model_dump(), second_seconds=time.monotonic() - started,
                       complete=(answer == confirmation), visible_answer=answer)
        save(args.output, receipt)
        if not receipt["complete"]:
            raise ValueError("The visible final answer did not return the tool confirmation")
    finally:
        client.close()


def run_native(args):
    cfg = read(args.native_config)
    flags = cfg["args"]
    model = Path(flags[flags.index("--model") + 1])
    case = read(args.case)
    cap = case["capacity"]
    flags[flags.index("--max-context") + 1] = str(cap)
    flags[flags.index("--ram-experts-gb") + 1] = "3"
    args.output.parent.mkdir(parents=True, exist_ok=True)
    config_path = args.output.with_name("server-config.json")
    save(config_path, cfg)
    server_folder = args.output.parent / "server"

    def launch(port):
        return [sys.executable, "-B", "-u", "-m", "serve.server", "--engine", "strata",
                "--offline", "--config", str(config_path), "--host", "127.0.0.1",
                "--port", str(port), "--no-api-key", "--no-fit-max-tokens"]

    with local_server(Path(cfg["exe"]), model, server_folder, 1, cap, launcher=launch,
                      exclusive_gpu=True, startup_timeout=1200) as base:
        subprocess.run([str(args.hermes_python), "-B", str(Path(__file__).resolve()),
                        "--url", base, "--repo", str(args.repo), "--case", str(args.case),
                        "--output", str(args.output)], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    endpoint = parser.add_mutually_exclusive_group(required=True)
    endpoint.add_argument("--url")
    endpoint.add_argument("--native-config", type=Path)
    parser.add_argument("--hermes-python", type=Path)
    for field in ("repo", "case", "output"):
        parser.add_argument("--" + field, required=True, type=Path)
    args = parser.parse_args()
    if args.native_config:
        if not args.hermes_python:
            parser.error("Supply the Windows Hermes interpreter for the real client transport")
        run_native(args)
    else:
        run(args)

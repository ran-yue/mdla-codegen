"""Rebuild the original P10 payload and prepare the two historical Android witnesses."""

import argparse
import importlib.util
import json
from pathlib import Path
import sys


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "codegen"))
from backend.device_plan import cache_payload, sha
from backend.multiflow_link40 import qualify_cache


def evidence_module():
    spec = importlib.util.spec_from_file_location("pair_evidence", ROOT / "evidence/aot40/verify.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True, type=Path, help="original P6.cache")
    parser.add_argument("--reference", required=True, type=Path, help="original P10.cache")
    parser.add_argument("--out", required=True, type=Path, help="new private staging directory")
    args = parser.parse_args()
    evidence = evidence_module()
    run = json.loads((evidence.HERE / "run.json").read_text(encoding="utf-8"))
    source, reference = args.source.read_bytes(), args.reference.read_bytes()
    identities = json.loads((ROOT / "codegen/fixtures/identities.json").read_text(encoding="utf-8"))
    for name, data in (("P6", source), ("P10", reference)):
        expected = identities["historical_caches"][name]["cache_sha256"]
        if sha(data) != expected:
            parser.error(f"{name} original cache digest mismatch")
    rebuilt = qualify_cache(source, reference, canonical=True)
    single, four = cache_payload(source)[1], cache_payload(rebuilt)[1]
    if rebuilt != reference or sha(single) != run["model_0_raw_dla_sha256"] or sha(four) != run["model_1_raw_dla_sha256"]:
        raise ValueError("qualified programs differ from device-tested pair")
    bundle = evidence.input_bundle(run)
    args.out.mkdir(parents=True, exist_ok=False)
    for name, data in [("P6-single.dla", single), ("P6-four.dla", four), ("samples.bin", bundle)]:
        (args.out / name).write_bytes(data)
        print(f"{name}  {len(data)} bytes  {sha(data)}")


if __name__ == "__main__":
    main()
